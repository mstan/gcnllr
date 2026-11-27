# SPDX-License-Identifier: MIT
"""Cold integrated native candidate; bounded boot discovery is not title QA.

The current source producer supports pristine GZLE01 only. Title hashes/pin live
in the caller's profile. No historical coverage receipts or initial RAM images
are accepted. Use a fresh output root; resuming/replacing immutable generations
is intentionally outside this small orchestration entry.
"""
from __future__ import annotations
import argparse
from contextlib import closing
import hashlib
import json
from pathlib import Path
import re
import sqlite3
import subprocess
import sys
from tempfile import TemporaryDirectory
import time


TOOLS = ('native_title.py', 'native_build.py', 'native_dol.py', 'native_rels.py',
         'native_module_system.py', 'native_system.py', 'native_memory_ownership.py',
         'reference_build.py', 'prepare_vectors.py', 'recompcore_firmware.py',
         'recompcore_apploader.py', 'recompcore_build.py', 'common.py',
         'firmware_module.py','firmware_module_build.py','firmware_blocks.py','firmware_services.py','firmware_native_gx.py')


def sha(path):
    h = hashlib.sha256()
    with Path(path).open('rb') as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b''):
            h.update(block)
    return h.hexdigest()


def read(path):
    return json.loads(Path(path).read_text(encoding='utf-8'))


def write(path, data):
    path = Path(path)
    path.parent.mkdir(parents=True, exist_ok=True)
    pending = path.with_suffix(path.suffix + '.tmp')
    pending.write_text(json.dumps(data, indent=2) + '\n', encoding='utf-8')
    pending.replace(path)


def identity(path):
    return {'path': str(Path(path).resolve()), 'sha256': sha(path)}


def seed_graphics_device_cache(directory: Path, source: Path) -> None:
    """Snapshot an existing Dawn cache into a new cache directory."""
    target = directory / 'dawn_cache.db'
    if target.exists() or not source.is_file():
        return
    try:
        # Copy committed rows, including rows still held in the source WAL.
        # The caller holds the destination profile lock.
        with TemporaryDirectory(dir=directory, prefix='device-cache-') as temporary:
            pending = Path(temporary) / target.name
            with closing(sqlite3.connect(source.resolve().as_uri() + '?mode=ro', uri=True)) as previous, \
                 closing(sqlite3.connect(pending)) as current:
                previous.backup(current)
            pending.replace(target)
    except (OSError, sqlite3.Error) as error:
        print(f'Could not reuse the graphics device cache: {error}', file=sys.stderr)


def checked_checkout(path, expected):
    # Deliberately identical to the title's existing exact clean-pin policy.
    actual = subprocess.check_output(['git', '-C', str(path), 'rev-parse', 'HEAD'], text=True).strip()
    dirty = subprocess.check_output(['git', '-C', str(path), 'status', '--porcelain',
                                     '--untracked-files=normal'], text=True).strip()
    if actual != expected or dirty:
        raise ValueError('Expected clean pinned checkout: ' + str(path))
    return actual


def verified_binary(receipt, key, base=None):
    path = Path(receipt[key])
    if not path.is_absolute() and base is not None:
        path = Path(base) / path
    path = path.resolve()
    if sha(path) != receipt['sha256']:
        raise ValueError('Built binary differs from receipt: ' + str(path))
    return path


def closure(host_path, module_path, bios, disc):
    host = read(host_path)
    exe = verified_binary(host, 'executable', Path(host_path).parent)
    configuration = host.get('configuration', {})
    if module_path is None:
        if configuration.get('title_cpu') != 'function-native':
            raise ValueError('The selected native host requires its title module')
        if configuration.get('firmware_cpu') == 'module':
            raise ValueError('The selected native host requires its BIOS module')
    module = read(module_path) if module_path is not None else None
    dll = verified_binary(module, 'module', Path(module_path).parent) if module_path is not None else None
    libraries = {}
    for name, expected in host['runtime_libraries'].items():
        if Path(name).name != name or '/' in name or '\\' in name:
            raise ValueError('Invalid runtime library name')
        actual = sha(exe.parent / name)
        if actual != expected:
            raise ValueError('Runtime library changed: ' + name)
        libraries[name] = actual
    files = {name: identity(bios / name) for name in ('ipl.bin', 'dsp_rom.bin', 'dsp_coef.bin')}
    if files['ipl.bin']['sha256'] != host['firmware']['identity']['ipl']:
        raise ValueError('IPL differs from native host')
    result = {'host_receipt': identity(host_path),
              'executable': {'path': str(exe), 'sha256': host['sha256']},
              'runtime_libraries': libraries, 'bios': files, 'disc': identity(disc)}
    if dll is not None:
        result.update(module_receipt=identity(module_path),
                      module={'path': str(dll), 'sha256': module['sha256']})
    return result


def inspect_log(text, code):
    summaries = []
    for line in text.splitlines():
        if line.startswith('{'):
            try:
                item = json.loads(line)
            except json.JSONDecodeError:
                continue
            if item.get('route') == 'native-bios-diagnostic':
                summaries.append(item)
    if len(summaries) != 1:
        raise ValueError('Expected one actual native terminal summary')
    summary = summaries[0]
    for key in ('pc', 'native_dispatches', 'cycles', 'cpu_interpreter_instructions',
                'native_misses', 'unsupported_instructions', 'unsupported_io'):
        if type(summary.get(key)) is not int or summary[key] < 0:
            raise ValueError('Invalid native terminal counter: ' + key)
    if summary['pc'] > 0xffffffff or not summary['native_dispatches'] or \
            any(summary[k] for k in ('cpu_interpreter_instructions', 'unsupported_instructions', 'unsupported_io')):
        raise ValueError('Probe is not a supported static native execution')
    if summary.get('dma_matches_original') is not True or not re.search(
            r'^\[system-native\] reset pc=FFF00100 ', text, re.M) or not re.search(
            r'^\[system-native\] bs1-handoff pc=81300000 matches-original=1 ', text, re.M):
        raise ValueError('Probe did not execute verified real reset/BS1 DMA')
    audio = re.findall(r'^\[system-native-audio\] provider=([12]) failed=(\d+) '
                       r'updates=\d+ dsp-cycles=\d+ native=(\d+) interpreter=(\d+) '
                       r'misses=(\d+) bindings=(\d+) ', text, re.M)
    if len(audio) != 1 or any(int(audio[0][i]) for i in (1, 3, 4)):
        raise ValueError('Probe has missing/failed/non-native DSP execution')
    stops = re.findall(r'^\[system-native-stop\] failed=([01])$', text, re.M)
    misses = re.findall(r'^\[system-native\] native-miss pc=([0-9A-F]{8})$', text, re.M)
    if summary['native_misses']:
        if summary['native_misses'] != 1 or code != 1 or stops != ['1'] or \
                misses != [f"{summary['pc']:08X}"]:
            raise ValueError('Expected one fail-closed native miss')
        ranges = re.findall(r'^\[system-native-miss-region\] address=([0-9A-F]{8}) '
                            r'size=(\d+) data=([0-9A-F]+)$', text, re.M)
        if len(ranges) != 1:
            raise ValueError('Expected one actual captured native region')
        start, size, payload = int(ranges[0][0], 16), int(ranges[0][1]), bytes.fromhex(ranges[0][2])
        if start & 3 or size & 3 or size != len(payload) or not 0 < size <= 0x3000 or not (
                0 <= start < start + size <= 0x1800000 or
                0x80000000 <= start < start + size <= 0x81800000) or not start <= summary['pc'] < start + size:
            raise ValueError('Captured region does not cover the failed PC')
        return summary, {'start': start, 'size': size, 'sha256': hashlib.sha256(payload).hexdigest()}
    if code or stops != ['0'] or misses or '[system-native] real-boot-native-title entered through verified live code' not in text:
        raise ValueError('Probe stopped without clean live title execution')
    if not re.search(r'^\[system-rel\] id=\d+ section=\d+ actual=[0-9A-F]{8} ', text, re.M):
        raise ValueError('Bounded probe did not observe live REL binding; increase coverage or run title QA')
    if audio[0][0] == '2' and (not int(audio[0][2]) or not int(audio[0][5])):
        raise ValueError('AOT probe did not retire bound native DSP code')
    return summary, None


def add_region(regions, region, initial_size):
    start, end = region['start'], region['start'] + region['size']
    if start < 0x81200000 + initial_size and 0x81200000 < end:
        raise ValueError('Miss overlaps original apploader; do not replace guarded source')
    for prior in regions:
        if start < prior['start'] + prior['size'] and prior['start'] < end:
            raise ValueError('Repeated/conflicting native coverage; no silent replacement')
    # dol_image currently permits seven text sections including the apploader.
    if len(regions) >= 6:
        raise ValueError('Current apploader producer supports at most six extra regions')
    regions.append(region)


def checked_capture(row):
    path = Path(row['path'])
    if identity(path) != row:
        raise ValueError('Sealed native capture receipt changed')
    proof = read(path)
    if proof.get('kind') != 'cold-native-coverage' or proof.get('failure') is not None or \
            proof.get('host_log') != identity(path.parent / 'host.log'):
        raise ValueError('Sealed native capture log changed or failed')
    summary, region = inspect_log((path.parent / 'host.log').read_text(encoding='utf-8'), proof['exit_code'])
    if region is None or region != proof['region'] or summary != proof['summary']:
        raise ValueError('Sealed native capture differs from its observed terminal result')
    for name, key in (('host-build.json', 'host_receipt'), ('module-build.json', 'module_receipt')):
        if sha(path.parent / name) != proof['identity'][key]['sha256']:
            raise ValueError('Sealed native producer receipt changed')


class Boundary:
    """Actual maintained producers; tests replace only process/bootstrap edges."""
    def __init__(self, framework, work, jobs):
        self.framework, self.work, self.jobs = framework, work, jobs
        sys.path.insert(0, str(framework / 'tools'))
        import common
        if Path(common.__file__).resolve() != framework / 'tools/common.py':
            raise ValueError('Imported another framework checkout')
        self.env = common.environment(work)

    def command(self, argv, log, *, allow_failure=False):
        from common import run
        return run(argv, env=self.env, log=log, cwd=self.framework, allow_failure=allow_failure).returncode

    def tool(self, name, args, tag):
        log = self.work / 'integrated-title/logs' / (tag + '.log')
        self.command([sys.executable, self.framework / 'tools' / name, *args], log)
        return log

    def bootstrap(self, bios):
        if (self.work / 'reference').exists():
            raise ValueError('Cold bootstrap requires a new reference output, never a historical stamp')
        from reference_build import ReferenceBuild
        b = ReferenceBuild(self.work, self.jobs, vulkan=False, coverage=True)
        b.configure()
        b.command('integrated-tools', [b.cmake, '--build', b.build, '--parallel', self.jobs,
                                     '--target', 'dolrecomp', 'ipl_descramble'])
        b.firmware(bios, link=False)
        compiler = b.build / 'reference/compiler' / ('dolrecomp' + b.suffix)
        descrambler = b.build / ('ipl_descramble' + b.suffix)
        proof = b.base / 'ipl.json'
        captured = Path(read(proof)['generated']).resolve().parents[1]
        write(self.work / 'integrated-title/bootstrap.json', {
            'kind': 'current-development-bootstrap-observation', 'accepted': False,
            'producer': identity(self.framework / 'tools/reference_build.py'),
            'reference_receipt': identity(proof), 'compiler': identity(compiler),
            'descrambler': identity(descrambler), 'runner': identity(b.runner),
            'captures': {name: identity(captured / name) for name in ('postdma.bin', 'lowmem.bin', 'handoff.bin')},
            'logs': {name: identity(b.logs / name) for name in ('true-reset-handoff.log', 'true-reset-vectors.log')},
            'qualification': 'development interpreter discovery; native output requires fresh independent execution'})
        return compiler, descrambler

    def probe(self, host_path, module_path, bios, disc, number, seconds, timeout):
        folder = self.work / 'integrated-title/probes' / f'{number:03d}'
        folder.mkdir(parents=True, exist_ok=False)
        before = closure(host_path, module_path, bios, disc)
        # Host builder overwrites its latest receipt on the next round. Keep
        # exact copies of the identities observed while this executable ran.
        for source, name in ((host_path, 'host-build.json'), (module_path, 'module-build.json')):
            (folder / name).write_bytes(source.read_bytes())
        (folder / 'data').mkdir()
        (folder / 'cache').mkdir()
        cmd = [before['executable']['path'], str(bios / 'ipl.bin'), '--boot', '--module',
               before['module']['path'], '--disc', str(disc), '--graphics', str(folder / 'data'),
               str(folder / 'cache'), '--hidden', '--mute', '--unpaced', '--guest-seconds',
               str(seconds), '--dispatch-limit', '2000000000']
        env = dict(self.env, SDL_VIDEO_WINDOW_ACTIVATE_WHEN_SHOWN='0')
        started = time.monotonic()
        failure = None
        try:
            with (folder / 'host.log').open('xb') as stream:
                # A finite outer deadline also handles an unresponsive native
                # provider. subprocess.run kills and reaps this direct child.
                completed = subprocess.run(cmd, cwd=Path(cmd[0]).parent, env=env,
                    stdout=stream, stderr=subprocess.STDOUT, timeout=timeout,
                    creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
            if closure(host_path, module_path, bios, disc) != before:
                raise ValueError('Probe inputs changed during execution')
            summary, region = inspect_log((folder / 'host.log').read_text(encoding='utf-8'), completed.returncode)
        except Exception as error:
            failure = repr(error)
            raise
        finally:
            write(folder / 'result.json', {'schema': 1, 'kind': 'cold-native-coverage',
                'identity': before, 'command': cmd, 'host_log': identity(folder / 'host.log') if (folder / 'host.log').is_file() else None,
                'summary': locals().get('summary'), 'region': locals().get('region'),
                'failure': failure, 'exit_code': locals().get('completed').returncode if 'completed' in locals() else None,
                'elapsed_seconds': time.monotonic() - started, 'qualification': 'bounded native discovery only; title QA required'})
        return folder / 'result.json', region


def provider_selection(a):
    selection = dict(cpu_memory=a.memory_mode, graphics=a.graphics,
                     gpu_copies=a.gx_copies, scheduler=a.scheduler, dsp=a.dsp,
                     memory_cache=a.memory_cache, sdk=a.sdk, title_math=a.title_math,
                     native_rel=getattr(a,'native_rel','checked'))
    selection['service_stack']=getattr(a,'service_stack','coupled')
    selection['gx_worker']=getattr(a,'gx_worker','synchronous')
    pipeline=getattr(a,'render_pipeline','auto')
    selection['render_pipeline']=('retail' if a.graphics=='aurora' else 'packet') if pipeline=='auto' else pipeline
    if selection['render_pipeline'] not in ('retail','packet') or (selection['render_pipeline']=='retail' and a.graphics!='aurora'):
        raise ValueError('Unknown or incompatible render pipeline')
    if selection['render_pipeline']=='retail':selection['gx_worker']='synchronous'
    preparation=getattr(a,'vertex_preparation','planned')
    if preparation not in ('planned','reference'):raise ValueError('Unknown vertex preparation')
    selection['vertex_preparation']=preparation if selection['render_pipeline']=='retail' else 'reference'
    selection['firmware_blocks']=getattr(a,'firmware_blocks','reference')
    selection['firmware_services']=getattr(a,'firmware_services','original')
    selection['firmware_sampler']=getattr(a,'firmware_sampler','reference')
    if selection['firmware_sampler'] not in ('reference','native'):raise ValueError('Unknown firmware sampler')
    if selection['firmware_sampler']=='native' and selection['firmware_services'] not in ('native-gx','native-gx-inline'):
        raise ValueError('Native sampler requires the verified native GX caller provider')
    selection['firmware_access']=getattr(a,'firmware_access','checked')
    if selection['firmware_access'] not in ('checked','spans'):raise ValueError('Unknown firmware access provider')
    if selection['firmware_access']=='spans' and selection['firmware_services'] not in ('sdk','native-gx','native-gx-inline'):raise ValueError('Firmware spans require native SDK services')
    selection['firmware_timing']=getattr(a,'firmware_timing','strict')
    if selection['firmware_timing'] not in ('strict','bounded'):raise ValueError('Unknown firmware timing provider')
    if selection['firmware_timing']=='bounded' and selection['firmware_services']=='original':raise ValueError('Bounded timing requires native SDK services')
    selection['firmware_cpu']=getattr(a,'firmware_cpu','reference')
    if selection['firmware_services'] in ('native-gx','native-gx-inline') and selection['firmware_cpu']!='module':raise ValueError('Native GX services require the native CPU module')
    owner=getattr(a,'copy_owner','auto')
    submission=getattr(a,'gx_submission','segmented')
    if submission not in ('segmented','batched','queued'):raise ValueError('Unknown graphics submission provider')
    if submission!='segmented' and a.gx_copies!='composed':raise ValueError('Batched/queued submission requires composed graphics')
    selection['gx_submission']=submission
    selection['gx_completion']=getattr(a,'gx_completion','physical')
    if selection['gx_completion'] not in ('physical','owned'):raise ValueError('Unknown graphics completion provider')
    if selection['gx_completion']=='owned' and a.gx_copies!='composed':raise ValueError('Owned completion requires composed graphics')
    if owner not in ('auto','whole','sliced'):raise ValueError('Unknown copy ownership provider')
    selection['copy_owner']=('sliced' if a.gx_copies=='composed' else 'whole') if owner=='auto' else owner
    if selection['copy_owner']=='sliced' and a.gx_copies!='composed':raise ValueError('Sliced ownership requires composed graphics')
    if a.gx_copies=='composed':selection['gx_worker']='synchronous'
    if a.graphics=='software':selection['gx_worker']='synchronous'
    if a.memory_mode not in ('guarded', 'eager') or a.gx_copies not in ('eager', 'resident','streamed','composed') or \
            a.scheduler not in ('immediate', 'lagged') or a.memory_cache not in ('hash', 'visible') or \
            a.sdk not in ('hle', 'lle') or type(a.title_math) is not bool or \
            selection['native_rel'] not in ('checked','observed') or selection['service_stack'] not in ('coupled','independent','native-video','native-memory') or \
            selection['gx_worker'] not in ('threaded','synchronous') or selection['firmware_blocks'] not in ('reference','prepared','lean','lean-memory','behaviour','behaviour-memory') or \
            selection['firmware_services'] not in ('original','sdk','native-gx','native-gx-inline') or selection['firmware_cpu'] not in ('reference','module'):
        raise ValueError('Unknown build-time provider selection')
    if selection['firmware_blocks'] in ('lean','lean-memory','behaviour','behaviour-memory') and selection['firmware_cpu']!='module':
        raise ValueError('Lean blocks require the native CPU module')
    if a.gx_copies in ('resident','streamed','composed') and (a.memory_mode != 'guarded' or a.graphics != 'aurora'):
        raise ValueError('Resident graphics requires guarded CPU memory and Aurora; no unobserved deferred copies')
    return selection


def host_configuration(providers):
    selection = {key: value for key, value in providers.items() if key != 'cpu_memory'}
    selection['firmware_gx_group'] = 'entries'
    selection['firmware_preparation'] = ('owned-layout' if providers['firmware_timing'] == 'bounded'
                                        else 'repeated-layout')
    return selection


def complete_native_probes(a, b, providers, firmware, module_path, compiler, image, result, stable):
    work, bios, disc = a.work_root.resolve(), a.bios.resolve(), a.disc.resolve()
    output = work / 'integrated-title/build.json'
    initial_size = int.from_bytes(image.read_bytes()[20:24], 'big')
    captures, regions = [], []
    for number in range(a.max_regions + 1):
        stable()
        for row in result['probes']:
            checked_capture(row)
        argv = ['--work-root', work, '--compiler', compiler, '--image', image, '--jobs', a.jobs]
        for capture in captures:
            argv += ['--region-capture', capture]
        log = b.tool('recompcore_apploader.py', argv, f'apploader-{number:03d}')
        app = Path(log.read_text(encoding='utf-8').splitlines()[-1]).resolve()
        if not app.is_relative_to(work / 'recompcore-system') or app.parts[-2:] != ('native', 'generated'):
            raise ValueError('Unexpected apploader producer output')
        argv = ['--work-root', work, '--firmware-native', firmware, '--apploader-native', app,
                '--jobs', a.jobs, '--graphics', a.graphics, '--gx-copies', a.gx_copies,
                '--scheduler', a.scheduler, '--dsp', a.dsp, '--bios', bios,
                '--memory-cache', a.memory_cache, '--sdk', a.sdk,
                '--native-rel', providers['native_rel']]
        argv += ['--service-stack',providers['service_stack']]
        argv += ['--gx-worker',providers['gx_worker']]
        argv += ['--render-pipeline',providers['render_pipeline']]
        argv += ['--vertex-preparation',providers['vertex_preparation']]
        argv += ['--firmware-blocks',providers['firmware_blocks']]
        argv += ['--firmware-services',providers['firmware_services']]
        argv += ['--firmware-timing',providers['firmware_timing']]
        argv += ['--firmware-access',providers['firmware_access']]
        argv += ['--firmware-sampler',providers['firmware_sampler']]
        argv += ['--firmware-cpu',providers['firmware_cpu']]
        argv += ['--copy-owner',providers['copy_owner']]
        argv += ['--gx-submission',providers['gx_submission']]
        argv += ['--gx-completion',providers['gx_completion']]
        if a.title_math:
            argv += ['--title-math']
        if a.dsp_aot_dir:
            argv += ['--dsp-aot-dir', a.dsp_aot_dir.resolve()]
        b.tool('recompcore_build.py', argv, f'host-{number:03d}')
        host_path = work / 'recompcore-system/native-build.json'
        expected_host = host_configuration(providers)
        if read(host_path).get('configuration') != expected_host:
            raise ValueError('Built host providers differ from requested provider group')
        capture, region = b.probe(host_path, module_path, bios, disc, number, a.probe_seconds, a.probe_timeout)
        result['probes'].append(identity(capture))
        write(output, result)
        if region is None:
            stable()
            result.update(status='candidate', host_receipt=identity(host_path), module_receipt=identity(module_path),
                apploader_receipt=identity(app.parents[1] / 'apploader-native.json'),
                qualification='built plus bounded real-reset/DOL/live-REL probe; controller/title QA unrun')
            write(output, result)
            return result
        if number >= a.max_regions:
            raise ValueError('Native discovery limit reached; no complete boot coverage claim')
        add_region(regions, region, initial_size)
        captures.append(capture)
    raise AssertionError('Unreachable coverage loop')


def resume_built(a, boundary_type=Boundary):
    """Continue an unprobed built checkpoint after an orchestration-only fix.

    No guest state is restored. The original bootstrap/build proofs remain
    sealed, and the actual native probes still start at real reset.
    """
    framework, work = a.framework.resolve(), a.work_root.resolve()
    output = work / 'integrated-title/build.json'
    prior = read(output)
    if prior.get('status') != 'failed' or prior.get('probes') or prior.get('failure') != \
            "ValueError('Built host providers differ from requested provider group')":
        raise ValueError('Continuation requires the fully built, unprobed provider-check checkpoint')
    original, profile = prior['inputs'], read(a.profile)
    if identity(a.resume_built_from)['sha256'] != original['profile']['sha256']:
        raise ValueError('Original profile snapshot changed')
    old_profile = read(a.resume_built_from)
    if {k:v for k,v in old_profile.items() if k != 'framework_commit'} != \
            {k:v for k,v in profile.items() if k != 'framework_commit'}:
        raise ValueError('Continuation cannot change title/profile inputs')
    checked_checkout(framework, profile['framework_commit'])
    old_commit = original['framework_commit']
    if not re.fullmatch('[0-9a-f]{40}', old_commit) or old_profile['framework_commit'] != old_commit:
        raise ValueError('Invalid original source identity')
    changed = subprocess.check_output(['git', '-C', str(framework), 'diff', '--name-only',
                                      old_commit, profile['framework_commit']], text=True).splitlines()
    if not set(changed) <= {'tools/native_title.py', 'tests/test_native_title.py'}:
        raise ValueError('Continuation cannot change compiled runtime sources')
    old_tool = subprocess.check_output(['git', '-C', str(framework), 'show',
                                       old_commit + ':tools/native_title.py'])
    tool_path = str(framework / 'tools/native_title.py')
    # Git stores LF, while the actual Windows producer may have used CRLF.
    normalized = old_tool.replace(b'\r\n', b'\n')
    if original['producers'][tool_path] not in {hashlib.sha256(data).hexdigest()
            for data in (normalized, normalized.replace(b'\n', b'\r\n'))}:
        raise ValueError('Original orchestrator identity changed')
    for name, expected in original['producers'].items():
        if name != tool_path and sha(name) != expected:
            raise ValueError('Continuation producer changed: ' + name)
    if identity(a.disc) != original['disc'] or any(identity(a.bios / name) != row
            for name,row in original['bios'].items()):
        raise ValueError('Continuation firmware/disc inputs changed')
    providers = provider_selection(a)
    if providers != original['providers']:
        raise ValueError('Continuation cannot change selected providers')
    for row in prior['steps']:
        if identity(row['receipt']['path']) != row['receipt']:
            raise ValueError('Original built-stage receipt changed')
    module_path = work / 'recompcore-system/firmware-module/built.json'
    if not any(row['name'] == 'built-firmware-module' and row['receipt'] == identity(module_path)
               for row in prior['steps']):
        raise ValueError('Continuation requires the completed shared CPU/firmware module')
    host_path = work / 'recompcore-system/native-build.json'
    if read(host_path)['configuration'] != host_configuration(providers):
        raise ValueError('Built host providers actually differ')
    closure(host_path, module_path, a.bios, a.disc)
    prepared = read(work / 'native/source-build/gcnllr-build.json')
    compiler = Path(prepared['inputs']['translator']['path'])
    if identity(compiler) != prepared['inputs']['translator']:
        raise ValueError('Original source translator changed')
    firmware = Path(read(work / 'recompcore-system/firmware.json')['generated'])
    image = work / 'integrated-title/extracted/sys/apploader.img'
    sealed = output.with_name('continued-build-source.json')
    if sealed.exists():
        raise ValueError('A continuation was already attempted; preserve its evidence')
    sealed.write_bytes(output.read_bytes())
    before = dict(original, framework_commit=profile['framework_commit'], profile=identity(a.profile),
                  producers=dict(original['producers'], **{tool_path:sha(tool_path)}))
    result = dict(prior, inputs=before, status='running', accepted=False,
        continuation={'prior_build':identity(sealed), 'original_profile':identity(a.resume_built_from),
                      'source_changes':changed, 'qualification':'orchestration-only continuation; no runtime source or state substitution'})
    result.pop('failure', None)
    write(output, result)
    def stable():
        checked_checkout(framework, profile['framework_commit'])
        if identity(a.profile) != before['profile'] or identity(a.disc) != before['disc'] or any(
                identity(a.bios / name) != row for name,row in before['bios'].items()) or any(
                sha(name) != expected for name,expected in before['producers'].items()):
            raise ValueError('Continuation inputs changed')
    try:
        return complete_native_probes(a, boundary_type(framework,work,a.jobs), providers, firmware,
                                      module_path, compiler, image, result, stable)
    except Exception as error:
        result.update(status='failed', failure=repr(error));write(output,result)
        raise


def build(a, boundary_type=Boundary):
    if getattr(a, 'resume_built_from', None):
        return resume_built(a, boundary_type)
    framework, work, profile_path = a.framework.resolve(), a.work_root.resolve(), a.profile.resolve()
    profile = read(profile_path)
    providers = provider_selection(a)
    checked_checkout(framework, profile['framework_commit'])
    if work == framework or work.is_relative_to(framework):
        raise ValueError('Keep generated outputs outside the clean framework checkout')
    if profile['disc_id'] != 'GZLE01' or profile.get('revision') != 0:
        raise ValueError('Current bluewake-windwaker producer supports GZLE01 revision 0 only')
    if sha(a.disc) != profile['disc_sha256']:
        raise ValueError('Disc differs from exact title profile')
    if a.jobs < 1 or not 1 <= a.max_regions <= 6 or a.probe_seconds < 1 or a.probe_timeout < 1:
        raise ValueError('Positive jobs/probe bounds and one to six extra regions required')
    if a.dsp not in ('hle', 'aot') or (a.dsp == 'aot') != bool(a.dsp_aot_dir):
        raise ValueError('Candidate requires HLE or AOT with its explicit prepared catalog')
    bios, disc = a.bios.resolve(), a.disc.resolve()
    for name, size in (('ipl.bin', 0x200000), ('dsp_rom.bin', 8192), ('dsp_coef.bin', 4096)):
        if (bios / name).stat().st_size != size:
            raise ValueError('Invalid original BIOS extent: ' + name)
    for name in ('reference', 'native', 'recompcore-system', 'integrated-title'):
        if (work / name).exists():
            raise ValueError('Use a fresh cold output root; existing output: ' + name)
    source_inputs = {str(framework / 'tools' / name): sha(framework / 'tools' / name) for name in TOOLS}
    source_inputs[str(framework / 'donors.lock.json')] = sha(framework / 'donors.lock.json')
    before = {'profile': identity(profile_path), 'disc': identity(disc),
              'bios': {name: identity(bios / name) for name in ('ipl.bin', 'dsp_rom.bin', 'dsp_coef.bin')},
              'producers': source_inputs, 'framework_commit': profile['framework_commit'], 'providers': providers}
    result = {'schema': 1, 'inputs': before, 'status': 'running', 'accepted': False,
              'qualification': 'unrun cold candidate; title QA required', 'steps': [], 'probes': []}
    output = work / 'integrated-title/build.json'
    write(output, result)
    def stable():
        checked_checkout(framework, profile['framework_commit'])
        if identity(profile_path) != before['profile'] or identity(disc) != before['disc'] or any(
                identity(bios / name) != row for name, row in before['bios'].items()) or any(
                sha(Path(name)) != expected for name, expected in source_inputs.items()):
            raise ValueError('Cold workflow inputs changed')
    def step(name, path):
        result['steps'].append({'name': name, 'receipt': identity(path)})
        write(output, result)
    try:
        b = boundary_type(framework, work, a.jobs)
        base = work / 'native/source-build'
        composite, game = base / 'composite-src', base / 'game'
        b.tool('native_build.py', ['--disc', disc, '--work-root', work, '--out', base,
                                  '--jobs', a.jobs, '--prepare-only'], 'prepare-source')
        prepared = read(base / 'gcnllr-build.json')
        if prepared.get('requested_action') != 'prepare' or prepared.get('prepared_completed') is not True or \
                prepared.get('build_completed') is not False or prepared.get('disc_sha256') != profile['disc_sha256'] or \
                any(prepared.get('completed_actions', {}).get(k) is not False for k in ('module', 'app', 'package')):
            raise ValueError('Expected actual source-only prepared donor receipt')
        if sha(game / 'main.dol') != profile['dol_sha256']:
            raise ValueError('Extracted DOL differs from title profile')
        producer = prepared['outputs']['prepared_blocks']
        compiler_row = prepared['inputs']['translator']
        if Path(producer['path']).resolve() != base / 'prepared-blocks.json' or \
                sha(producer['path']) != producer['sha256'] or \
                identity(compiler_row['path']) != compiler_row:
            raise ValueError('Source producer/translator identity changed')
        compiler = Path(compiler_row['path'])
        step('prepared-source', base / 'gcnllr-build.json')
        dol_out, rel_out = work / 'recompcore-system/dol', work / 'recompcore-system/rels'
        b.tool('native_dol.py', ['--composite', composite, '--out', dol_out,
                               '--producer-receipt', producer['path']], 'adapt-dol')
        step('adapted-dol', dol_out / 'module-system.json')
        rel_args=['--composite',composite,'--files',game,'--out',rel_out,
                  '--work-root',work,'--dol-adaptation',dol_out/'module-system.json',
                  '--game-id',profile['disc_id'],'--jobs',a.jobs,'--memory-mode',a.memory_mode]
        if providers['firmware_cpu']=='reference':
            rel_args+=['--build-directory',work/'native/module']
        b.tool('native_rels.py',rel_args,'build-module' if providers['firmware_cpu']=='reference' else 'prepare-module')
        module_path=None
        if providers['firmware_cpu']=='reference':
            module_path=rel_out/'built.json';verified_binary(read(module_path),'module')
            if read(module_path).get('rel_adaptation',{}).get('module_memory',{}).get('mode')!=a.memory_mode:
                raise ValueError('Built CPU memory policy differs from requested provider group')
            step('built-module',module_path)
        else:
            if read(rel_out/'native-rels.json').get('module_memory',{}).get('mode')!=a.memory_mode:
                raise ValueError('Prepared CPU memory policy differs from requested provider group')
            step('prepared-module',rel_out/'native-rels.json')
        old_compiler, descrambler = b.bootstrap(bios)
        proof_path = work / 'reference/ipl.json'
        proof = read(proof_path)
        captured = Path(proof['generated']).resolve().parents[1]
        if not captured.is_relative_to(work / 'reference'):
            raise ValueError('Bootstrap capture is outside this fresh workflow')
        step('development-bootstrap', proof_path)
        step('current-bootstrap-observation', work / 'integrated-title/bootstrap.json')
        extracted = work / 'integrated-title/extracted'
        b.command([old_compiler, 'extract', '--native-only', disc, extracted],
                  work / 'integrated-title/logs/extract-apploader.log')
        if sha(extracted / 'sys/main.dol') != profile['dol_sha256']:
            raise ValueError('Original apploader extraction has a different DOL')
        image = extracted / 'sys/apploader.img'
        payload = image.read_bytes()
        if len(payload) < 32:
            raise ValueError('Truncated original apploader')
        initial_size = int.from_bytes(payload[20:24], 'big')
        b.tool('recompcore_firmware.py', ['--work-root', work, '--ipl', bios / 'ipl.bin',
               '--compiler', compiler, '--descrambler', descrambler, '--post-dma', captured / 'postdma.bin',
               '--vectors', captured / 'lowmem.bin', '--bootstrap-receipt', proof_path, '--jobs', a.jobs], 'native-firmware')
        firmware = Path(read(work / 'recompcore-system/firmware.json')['generated']).resolve()
        step('native-firmware', work / 'recompcore-system/firmware.json')
        if providers['firmware_cpu']=='module':
            output_module=work/'recompcore-system/firmware-module'
            b.tool('firmware_module_build.py',['--work-root',work,'--composite',composite,
                   '--rels',rel_out,'--firmware-native',firmware,'--out',output_module,
                   '--build-directory',work/'native/firmware-module','--game-id',profile['disc_id'],
                   '--jobs',a.jobs,'--blocks',providers['firmware_blocks']], 'build-firmware-module')
            module_path=output_module/'built.json'
            built_module=read(module_path);verified_binary(built_module,'module')
            expected={'cpu_memory':a.memory_mode,'firmware_cpu':'module','firmware_blocks':providers['firmware_blocks']}
            if built_module.get('configuration')!=expected:
                raise ValueError('Built firmware module differs from requested CPU providers')
            step('built-firmware-module',module_path)
        return complete_native_probes(a, b, providers, firmware, module_path, compiler,
                                      image, result, stable)
    except Exception as error:
        result.update(status='failed', failure=repr(error))
        write(output, result)
        raise


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--framework', type=Path, required=True)
    p.add_argument('--profile', type=Path, required=True)
    p.add_argument('--work-root', type=Path, required=True)
    p.add_argument('--disc', type=Path, required=True)
    p.add_argument('--bios', type=Path, required=True)
    p.add_argument('--jobs', type=int, default=1)
    p.add_argument('--graphics', choices=('aurora', 'software'), default='aurora')
    p.add_argument('--vertex-preparation',choices=('planned','reference'),default='planned')
    p.add_argument('--render-pipeline', choices=('auto','retail','packet'), default='auto')
    p.add_argument('--memory-mode', choices=('guarded', 'eager'), default='guarded')
    p.add_argument('--gx-copies', choices=('eager', 'resident','streamed','composed'), default='eager')
    p.add_argument('--copy-owner',choices=('auto','whole','sliced'),default='auto')
    p.add_argument('--gx-submission',choices=('segmented','batched','queued'),default='segmented')
    p.add_argument('--gx-completion',choices=('physical','owned'),default='physical')
    p.add_argument('--gx-worker',choices=('threaded','synchronous'),default='synchronous')
    p.add_argument('--firmware-blocks',choices=('reference','prepared','lean','lean-memory','behaviour','behaviour-memory'),default='reference')
    p.add_argument('--firmware-services',choices=('original','sdk','native-gx','native-gx-inline'),default='original')
    p.add_argument('--firmware-timing',choices=('strict','bounded'),default='strict')
    p.add_argument('--firmware-sampler',choices=('reference','native'),default='reference')
    p.add_argument('--firmware-access',choices=('checked','spans'),default='checked')
    p.add_argument('--firmware-cpu',choices=('reference','module'),default='reference')
    p.add_argument('--service-stack',choices=('coupled','independent','native-video','native-memory'),default='coupled')
    p.add_argument('--scheduler', choices=('immediate', 'lagged'), default='immediate')
    p.add_argument('--native-rel', choices=('checked','observed'), default='checked')
    p.add_argument('--memory-cache', choices=('hash', 'visible'), default='visible')
    p.add_argument('--sdk', choices=('hle', 'lle'), default='hle')
    p.add_argument('--title-math', action='store_true', help='Optional title-package acceleration')
    p.add_argument('--dsp', choices=('hle', 'aot'), default='hle')
    p.add_argument('--dsp-aot-dir', type=Path)
    p.add_argument('--max-regions', type=int, default=6)
    p.add_argument('--probe-seconds', type=int, default=60)
    p.add_argument('--probe-timeout', type=int, default=600)
    p.add_argument('--resume-built-from', type=Path,
                   help='Original profile snapshot for an unprobed, metadata-only failed built checkpoint')
    a = p.parse_args()
    if Path(__file__).resolve() != a.framework.resolve() / 'tools/native_title.py':
        p.error('Install this entry in the exact clean pinned framework; no private-source execution bypass')
    result = build(a)
    print(json.dumps({'status': result['status'], 'accepted': result['accepted'],
                      'receipt': str(a.work_root / 'integrated-title/build.json')}))


if __name__ == '__main__':
    main()
