# SPDX-License-Identifier: MIT
"""Build the original-disc block-native recipe declared by the title profile.

Title identity and hook bodies come from the consumer. Existing build trees are
retained for incremental compilation; generated inputs remain in the build tree.
"""
from __future__ import annotations
import argparse
import hashlib
import json
from pathlib import Path
import re
import sqlite3
import subprocess
import sys


TOOLS = ('native_title.py', 'native_build.py', 'native_dol.py', 'native_rels.py',
         'native_module_system.py', 'native_system.py', 'native_memory_ownership.py',
         'reference_build.py', 'prepare_vectors.py', 'recompcore_firmware.py',
         'recompcore_apploader.py', 'recompcore_build.py', 'common.py', 'workflow_support.py', 'debug_transport.py',
         'firmware_module.py','firmware_module_build.py','firmware_blocks.py','title_providers.py')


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


def resume_dol_adaptation(composite, out, producer):
    """Replay recorded adaptations after the donor regenerated original chunks."""
    import native_dol
    import native_module_system
    path=out/'module-system.json'
    if not path.is_file():return
    receipt=read(path)
    if receipt.get('schema')!=1 or Path(receipt['source']).resolve()!=(composite/'chunks_dol').resolve():
        raise ValueError('Different retained DOL preparation')
    expected={Path(native_dol.__file__):receipt['generator'],
              Path(native_module_system.__file__):receipt['system_adapter'],
              Path(native_dol.__file__).with_name('native_system.py'):receipt['system_codegen'],
              producer:receipt['input_producer']['sha256']}
    if Path(receipt['input_producer']['path']).resolve()!=producer.resolve() or any(sha(p)!=v for p,v in expected.items()):
        raise ValueError('Retained DOL producer changed')
    incoming=receipt['incoming_composite'];names={r['name'] for r in receipt['files']}
    if (native_dol.tree_digest(incoming)!=receipt['incoming_digest'] or
        read(producer).get('final_digest')!=receipt['incoming_digest'] or
        names!=set(native_dol.original_dol(incoming)) or len(names)!=len(receipt['files'])):
        raise ValueError('Retained DOL provenance changed')
    for directory in (composite/'chunks_dol',out/'original'):
        if native_dol.linked(directory) or {p.name for p in directory.iterdir()}!=names:
            raise ValueError('Retained DOL source set changed')
    pending=[]
    for row in receipt['files']:
        if Path(row['name']).name!=row['name']:raise ValueError('Invalid retained DOL basename')
        source=composite/'chunks_dol'/row['name'];backup=out/'original'/row['name']
        if native_dol.linked(source) or native_dol.linked(backup) or sha(backup)!=row['before']:
            raise ValueError('Retained DOL original changed: '+row['name'])
        current=sha(source)
        if current not in (row['before'],row['after']):
            raise ValueError('Unexpected regenerated DOL source: '+row['name'])
        original=backup.read_bytes();body=original.decode('utf-8').replace('\r\n','\n').replace('\r','\n')
        adapted,counts=native_module_system.resolve(body)
        output=original if adapted==body else adapted.encode('utf-8')
        if (hashlib.sha256(output).hexdigest()!=row['after'] or counts!=row['operations'] or
            adapted.count('ppc_fallback_instruction(')!=row['unresolved_sites']):
            raise ValueError('Retained DOL adaptation changed: '+row['name'])
        if current!=row['after']:pending.append((source,current,output))
    # Validate every body before restoring any; the strict verifier stays intact.
    for source,current,output in pending:
        if sha(source)!=current:raise ValueError('Regenerated DOL changed during resume')
        source.write_bytes(output)
    native_dol.verify(receipt,out)


from device_cache import seed_graphics_device_cache


def checked_checkout(path, expected):
    # Deliberately identical to the title's existing exact clean-pin policy.
    actual = subprocess.check_output(['git', '-C', str(path), 'rev-parse', 'HEAD'], text=True).strip()
    dirty = subprocess.check_output(['git', '-C', str(path), 'status', '--porcelain',
                                     '--untracked-files=normal'], text=True).strip()
    if actual != expected or dirty:
        raise ValueError('Expected clean pinned checkout: ' + str(path))
    return actual


from workflow_support import verified_binary, runtime_closure as closure








class Boundary:
    """Actual maintained producers; tests replace only process/bootstrap edges."""
    def __init__(self, framework, work, jobs, *, cache=None):
        self.framework, self.work, self.jobs = framework, work, jobs
        self.cache=Path(cache or work.parent/'.gcnllr-cache').resolve()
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
        from title_build import build_compiler,build_donor_compiler
        _,descrambler=build_compiler(self.cache,self.jobs)
        return build_donor_compiler(self.cache,self.jobs),descrambler



def provider_selection(a):
    from common import resolve_gx_copies
    # The host build resolves the same auto from the same inputs, except eager
    # block CPU memory, which only this entry knows; complete_native_build
    # forwards the effective mode in that case.
    copies,source=resolve_gx_copies(a.graphics,a.gx_copies,cpu_memory=a.memory_mode)
    gpu_display=copies in ('gpu-owned-display','gpu-owned')
    selection = dict(cpu_memory=a.memory_mode, graphics=a.graphics,
                     gpu_copies=copies, gx_copies_source=source, scheduler=a.scheduler, dsp=a.dsp,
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
    if submission!='segmented' and copies!='composed' and not gpu_display:raise ValueError('Batched/queued submission requires composed or GPU-owned graphics')
    selection['gx_submission']='queued' if gpu_display else submission
    selection['gx_completion']=getattr(a,'gx_completion','physical')
    if selection['gx_completion'] not in ('physical','owned'):raise ValueError('Unknown graphics completion provider')
    if selection['gx_completion']=='owned' and copies!='composed' and not gpu_display:raise ValueError('Owned completion requires GPU-owned graphics')
    if owner not in ('auto','whole','sliced'):raise ValueError('Unknown copy ownership provider')
    selection['copy_owner']=('sliced' if copies=='composed' or gpu_display else 'whole') if owner=='auto' else owner
    if selection['copy_owner']=='sliced' and copies!='composed' and not gpu_display:raise ValueError('Sliced ownership requires GPU-owned graphics')
    if copies=='composed' or gpu_display:selection['gx_worker']='synchronous'
    if a.graphics=='software':selection['gx_worker']='synchronous'
    if a.memory_mode not in ('guarded', 'eager') or copies not in ('eager', 'resident','streamed','composed','gpu-owned-display','gpu-owned') or \
            a.scheduler not in ('immediate', 'lagged') or a.memory_cache not in ('hash', 'visible') or \
            a.sdk not in ('hle', 'lle') or type(a.title_math) is not bool or \
            selection['native_rel'] not in ('checked','observed') or selection['service_stack'] not in ('coupled','independent','native-video','native-memory') or \
            selection['gx_worker'] not in ('threaded','synchronous') or selection['firmware_blocks'] not in ('reference','prepared','lean','lean-memory','behaviour','behaviour-memory') or \
            selection['firmware_services'] not in ('original','sdk','native-gx','native-gx-inline') or selection['firmware_cpu'] not in ('reference','module'):
        raise ValueError('Unknown build-time provider selection')
    if selection['firmware_blocks'] in ('lean','lean-memory','behaviour','behaviour-memory') and selection['firmware_cpu']!='module':
        raise ValueError('Lean blocks require the native CPU module')
    if copies in ('resident','streamed','composed','gpu-owned-display','gpu-owned') and (a.memory_mode != 'guarded' or a.graphics != 'aurora'):
        raise ValueError('Resident graphics requires guarded CPU memory and Aurora; no unobserved deferred copies')
    return selection


def forwarded_gx_copies(a,providers):
    """The --gx-copies value for the host build: auto when the host resolves the
    same mode itself (its receipt then records the engine default), otherwise
    the mode this entry resolved from its block CPU memory."""
    from common import resolve_gx_copies
    if a.gx_copies=='auto' and providers['gpu_copies']==resolve_gx_copies(a.graphics)[0]:return 'auto'
    return providers['gpu_copies']


def host_configuration(providers):
    selection = {key: value for key, value in providers.items() if key not in ('cpu_memory','gx_copies_source')}
    selection['firmware_gx_group'] = 'entries'
    selection['firmware_preparation'] = ('owned-layout' if providers['firmware_timing'] == 'bounded'
                                        else 'repeated-layout')
    return selection


def complete_native_build(a,b,providers,firmware,module_path,compiler,image,result,stable):
    work,bios=a.work_root.resolve(),a.bios.resolve() if a.bios else None
    output=work/'integrated-title/build.json'
    stable()
    from recompcore_apploader import prepare
    app=prepare(work,compiler,image,a.jobs)
    argv = ['--work-root', work, '--apploader-native', app,
            '--jobs', a.jobs, '--graphics', a.graphics, '--gx-copies', forwarded_gx_copies(a,providers),
            '--scheduler', a.scheduler, '--dsp', a.dsp,
            '--memory-cache', a.memory_cache, '--sdk', a.sdk,
            '--native-rel', providers['native_rel']]
    if bios:argv += ['--bios',bios,'--firmware-native',firmware]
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
    argv+=['--quality',a.quality]
    if a.development:argv+=['--development']
    if a.title_math:
        argv += ['--title-math']
    if a.dsp_aot_dir:
        argv += ['--dsp-aot-dir', a.dsp_aot_dir.resolve()]
    b.tool('recompcore_build.py', argv, 'native-host')
    host_path = work / 'recompcore-system/native-build.json'
    stable()
    result.update(status='candidate',host_receipt=identity(host_path),module_receipt=identity(module_path),
        apploader_receipt=identity(app.parents[1]/'apploader-native.json'),
        qualification='built native player; launcher Play and owner review unrun')
    write(output,result)
    return result




def build(a, boundary_type=Boundary):
    framework, work, profile_path = a.framework.resolve(), a.work_root.resolve(), a.profile.resolve()
    cache=Path(getattr(a,'cache',None) or work.parent/'.gcnllr-cache').resolve()
    profile = read(profile_path)
    providers = provider_selection(a)
    framework_commit=checked_checkout(framework,subprocess.check_output(['git','-C',str(framework),'rev-parse','HEAD'],text=True).strip())
    if work == framework or work.is_relative_to(framework):
        raise ValueError('Keep generated outputs outside the clean framework checkout')
    if sha(a.disc) != profile['disc_sha256']:
        raise ValueError('Disc differs from exact title profile')
    if a.jobs < 1:
        raise ValueError('Positive build parallelism required')
    if a.dsp not in ('hle', 'aot') or (a.dsp == 'aot') != bool(a.dsp_aot_dir):
        raise ValueError('Candidate requires HLE or AOT with its explicit prepared catalog')
    bios, disc = a.bios.resolve() if a.bios else None, a.disc.resolve()
    if not bios and (a.dsp!='hle' or providers['firmware_cpu']=='module'):
        raise ValueError('Original firmware and DSP providers need --bios')
    bios_files=[('ipl.bin',0x200000)] if bios else []
    if a.dsp!='hle':bios_files += [('dsp_rom.bin',8192),('dsp_coef.bin',4096)]
    for name, size in bios_files:
        if (bios / name).stat().st_size != size:
            raise ValueError('Invalid original BIOS extent: ' + name)
    previous=work/'integrated-title/build.json'
    if previous.is_file() and read(previous)['inputs']['disc']['sha256']!=sha(disc):
        raise ValueError('The existing build tree belongs to another original disc')
    source_inputs = {str(framework / 'tools' / name): sha(framework / 'tools' / name) for name in TOOLS}
    source_inputs[str(framework / 'donors.lock.json')] = sha(framework / 'donors.lock.json')
    before = {'profile': identity(profile_path), 'disc': identity(disc),
              'bios': {name: identity(bios / name) for name,_ in bios_files},
              'producers': source_inputs, 'framework_commit': framework_commit, 'providers': providers}
    result = {'schema': 1, 'inputs': before, 'build_cache':str(cache), 'status': 'running', 'accepted': False,
              'qualification': 'native build; launcher Play and owner review pending', 'steps': []}
    output = work / 'integrated-title/build.json'
    write(output, result)
    def stable():
        checked_checkout(framework, framework_commit)
        if identity(profile_path) != before['profile'] or identity(disc) != before['disc'] or any(
                identity(bios / name) != row for name, row in before['bios'].items()) or any(
                sha(Path(name)) != expected for name, expected in source_inputs.items()):
            raise ValueError('Cold workflow inputs changed')
    def step(name, path):
        result['steps'].append({'name': name, 'receipt': identity(path)})
        write(output, result)
    try:
        b = boundary_type(framework, work, a.jobs,cache=cache)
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
        resume_dol_adaptation(composite,dol_out,Path(producer['path']))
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
        if bios:_,descrambler=b.bootstrap(bios)
        import title_generation
        title_generation.configure(profile_path)
        title_generation.prepare(disc,work,include_rels=True)
        image=work/'apploader.img'
        if image.stat().st_size<32:raise ValueError('Truncated original apploader')
        if not bios:
            return complete_native_build(a,b,providers,None,module_path,compiler,image,result,stable)
        b.tool('recompcore_firmware.py', ['--work-root', work, '--ipl', bios / 'ipl.bin',
               '--compiler', compiler, '--descrambler', descrambler, '--jobs', a.jobs], 'native-firmware')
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
        return complete_native_build(a, b, providers, firmware, module_path, compiler,
                                      image, result, stable)
    except Exception as error:
        result.update(status='failed', failure=repr(error))
        write(output, result)
        raise


def parser():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--framework', type=Path, required=True)
    p.add_argument('--profile', type=Path, required=True)
    p.add_argument('--work-root', type=Path, required=True)
    p.add_argument('--cache', type=Path)
    p.add_argument('--disc', type=Path, required=True)
    p.add_argument('--bios', type=Path)
    p.add_argument('--jobs', type=int, default=1)
    p.add_argument('--quality',choices=('quick','release'),default='quick')
    p.add_argument('--development',action='store_true')
    p.add_argument('--graphics', choices=('aurora', 'software'), default='aurora')
    p.add_argument('--vertex-preparation',choices=('planned','reference'),default='planned')
    p.add_argument('--render-pipeline', choices=('auto','retail','packet'), default='auto')
    p.add_argument('--memory-mode', choices=('guarded', 'eager'), default='guarded')
    p.add_argument('--gx-copies', choices=('auto','eager', 'resident','streamed','composed','gpu-owned-display','gpu-owned'), default='auto',
                   help='EFB copy ownership; auto is gpu-owned on Aurora with guarded memory, otherwise eager')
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
    return p


def main():
    p = parser()
    a = p.parse_args()
    if Path(__file__).resolve() != a.framework.resolve() / 'tools/native_title.py':
        p.error('Install this entry in the exact clean pinned framework; no private-source execution bypass')
    result = build(a)
    print(json.dumps({'status': result['status'], 'accepted': result['accepted'],
                      'receipt': str(a.work_root / 'integrated-title/build.json')}))


if __name__ == '__main__':
    main()
