# SPDX-License-Identifier: MIT
"""Orchestration contracts. All compiler/bootstrap/native process boundaries are mocked."""
from __future__ import annotations
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import tempfile
import types
import unittest
from unittest.mock import patch

STAGE = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location('staged_native_title', STAGE / 'tools/native_title.py')
tool = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(tool)


def put(path, data=b'x'):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return path


def log_text(pc=None, *, physical=True, rel=True):
    summary = dict(route='native-bios-diagnostic', passed=False, pc=pc if pc is not None else 0x80004000,
                   native_dispatches=12345, cycles=789000, cpu_interpreter_instructions=0,
                   native_misses=int(pc is not None), unsupported_instructions=0,
                   unsupported_io=0, dma_matches_original=True)
    lines = ['[system-native] reset pc=FFF00100 ipl=original cpu-abi=6',
             '[system-native] bs1-handoff pc=81300000 matches-original=1 crc=12345678']
    if pc is not None:
        start = (pc & ~4095) if physical else 0x80000000 | (pc & 0x1ffff000)
        extent = 0x3000 if start == 0 else 4096
        lines += [f'[system-native] native-miss pc={pc:08X}',
                  f'[system-native-miss-region] address={start:08X} size={extent} data=' + '60000000' * (extent // 4)]
    else:
        lines += ['[system-native] real-boot-native-title entered through verified live code']
        if rel:
            lines += ['[system-rel] id=7 section=1 actual=80500000 canonical=10000000 size=4096']
    lines += [json.dumps(summary),
              '[system-native-audio] provider=1 failed=0 updates=20 dsp-cycles=100 native=0 interpreter=0 misses=0 bindings=0 pc=0000 pcm-frames=5',
              f'[system-native-stop] failed={int(pc is not None)}']
    return '\n'.join(lines) + '\n'


class FlowBoundary:
    instances = []
    scenario = [0x00305014, 0x812fff84, None]
    tamper = None

    def __init__(self, framework, work, jobs):
        self.framework, self.work, self.jobs = framework, work, jobs
        self.commands = []
        self.built = 0
        self.__class__.instances.append(self)

    def command(self, argv, log, *, allow_failure=False):
        argv = list(map(str, argv))
        self.commands.append(argv)
        put(log, b'mocked process boundary\n')
        if 'extract' in argv:
            out = Path(argv[-1])
            put(out / 'sys/main.dol', b'original DOL')
            # Real header: entry at 16, first stage size at 20, trailer at 24.
            import struct
            header = bytearray(32)
            struct.pack_into('>3I', header, 16, 0x81200000, 4, 0)
            put(out / 'sys/apploader.img', header + bytes.fromhex('60000000'))
        return 0

    def tool(self, name, args, tag):
        argv = list(map(str, args))
        self.commands.append([name, *argv])
        def value(flag):
            return Path(argv[argv.index(flag) + 1])
        log = self.work / 'integrated-title/logs' / (tag + '.log')
        put(log, b'mocked process boundary\n')
        if name == 'native_build.py':
            base = value('--out')
            translator = put(base / 'dolrecomp/dolrecomp.exe', b'actual translator fixture')
            put(base / 'game/main.dol', b'original DOL')
            producer = base / 'prepared-blocks.json'
            tool.write(producer, {'final_digest': 'fixture-only'})
            put(base / 'composite-src/chunks_dol/chunk.c')
            receipt = dict(requested_action='prepare', prepared_completed=True, build_completed=False,
                           disc_sha256=tool.sha(value('--disc')),
                           completed_actions=dict(module=False, app=False, package=False),
                           inputs={'translator': tool.identity(translator)},
                           outputs={'prepared_blocks': tool.identity(producer)})
            if self.tamper == 'full-build':
                receipt['completed_actions']['app'] = True
            tool.write(base / 'gcnllr-build.json', receipt)
        elif name == 'native_dol.py':
            tool.write(value('--out') / 'module-system.json', {'schema': 1, 'original_producer': str(value('--producer-receipt'))})
        elif name == 'native_rels.py':
            memory = argv[argv.index('--memory-mode') + 1]
            if self.tamper == 'module-memory':
                memory = 'eager' if memory == 'guarded' else 'guarded'
            tool.write(value('--out')/'native-rels.json',{'module_memory':{'mode':memory}})
            if '--build-directory' in argv:
                dll=put(value('--build-directory')/'gGZLE01_recomp.dll',b'native module')
                tool.write(value('--out')/'built.json',{'module':str(dll),'sha256':tool.sha(dll),
                    'rel_adaptation':{'module_memory':{'mode':memory}}})
        elif name == 'firmware_module_build.py':
            dll=put(value('--build-directory')/'gGZLE01_recomp.dll',b'shared BIOS/title module')
            memory=tool.read(value('--rels')/'native-rels.json')['module_memory']['mode']
            if self.tamper=='firmware-module-memory':memory='wrong-policy'
            tool.write(value('--out')/'built.json',{'module':str(dll),'sha256':tool.sha(dll),
                'configuration':{'cpu_memory':memory,'firmware_cpu':'module',
                                 'firmware_blocks':argv[argv.index('--blocks')+1]}})
        elif name == 'recompcore_firmware.py':
            generated = self.work / 'recompcore-system/firmware-test/native/generated'
            put(generated / 'generated.h')
            tool.write(self.work / 'recompcore-system/firmware.json', {'generated': str(generated)})
        elif name == 'recompcore_apploader.py':
            app = self.work / f'recompcore-system/apploader-{self.built}/native/generated'
            put(app / 'generated.h')
            tool.write(app.parents[1] / 'apploader-native.json', {'initialization': 'none', 'fixture': True})
            log.write_text(str(app) + '\n', encoding='utf-8')
        elif name == 'recompcore_build.py':
            self.built += 1
            exe = put(self.work / 'native/app/native.exe', f'native host round {self.built}'.encode())
            runtime = put(exe.parent / 'SDL3.dll', b'fixture runtime')
            configuration = {key: argv[argv.index(flag) + 1] for key, flag in (
                ('graphics', '--graphics'), ('gpu_copies', '--gx-copies'),
                ('render_pipeline', '--render-pipeline'),
                ('vertex_preparation', '--vertex-preparation'),
                ('copy_owner','--copy-owner'),
                ('gx_submission','--gx-submission'),
                ('gx_completion','--gx-completion'),
                ('scheduler', '--scheduler'), ('native_rel', '--native-rel'), ('dsp', '--dsp'),
                ('service_stack','--service-stack'),
                ('gx_worker','--gx-worker'),
                ('firmware_blocks','--firmware-blocks'),
                ('firmware_services','--firmware-services'),
                ('firmware_timing','--firmware-timing'),
                ('firmware_access','--firmware-access'),
                ('firmware_sampler','--firmware-sampler'),
                ('firmware_cpu','--firmware-cpu'),
                ('memory_cache', '--memory-cache'), ('sdk', '--sdk'))}
            configuration['title_math'] = '--title-math' in argv
            # Actual host receipts include these derived provider settings.
            configuration['firmware_gx_group'] = 'entries'
            configuration['firmware_preparation'] = ('owned-layout' if
                configuration['firmware_timing'] == 'bounded' else 'repeated-layout')
            if self.tamper == 'host-providers':
                configuration['scheduler'] = 'wrong-provider'
            tool.write(self.work / 'recompcore-system/native-build.json', {
                'executable': str(exe), 'sha256': tool.sha(exe),
                'configuration': configuration,
                'runtime_libraries': {runtime.name: tool.sha(runtime)},
                'firmware': {'identity': {'ipl': tool.sha(value('--bios') / 'ipl.bin')}}})
        else:
            raise AssertionError('Unexpected producer: ' + name)
        return log

    def bootstrap(self, bios):
        captured = self.work / 'reference/ipl-fixture'
        generated = captured / 'complete/generated'
        put(generated / 'generated.h')
        tool.write(self.work / 'reference/ipl.json', {'generated': str(generated)})
        tool.write(self.work / 'integrated-title/bootstrap.json', {'fixture': 'not actual bootstrap proof'})
        compiler = put(self.work / 'reference/build/reference/compiler/dolrecomp.exe')
        descrambler = put(self.work / 'reference/build/ipl_descramble.exe')
        return compiler, descrambler

    def probe(self, host_path, module_path, bios, disc, number, seconds, timeout):
        # Reuse the REAL sealing/analysis control flow. Only native process
        # creation is mocked; actual receipt and library hashing still runs.
        boundary = tool.Boundary.__new__(tool.Boundary)
        boundary.work, boundary.env = self.work, {}
        pc = self.scenario[number]
        def process(argv, **kwargs):
            text = log_text(pc)
            if self.tamper == 'library-during-run':
                put(Path(argv[0]).parent / 'SDL3.dll', b'changed during native process')
            if self.tamper == 'disc-during-run':
                put(disc, b'changed disc')
            kwargs['stdout'].write(text.encode())
            return subprocess.CompletedProcess(argv, int(pc is not None))
        with patch.object(tool.subprocess, 'run', side_effect=process):
            result = boundary.probe(host_path, module_path, bios, disc, number, seconds, timeout)
        if self.tamper == 'captured-log-after-run':
            put(result[0].parent / 'host.log', b'changed after probe sealing')
        return result


class Fixture(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix='gcnllr-title-contract-',
            dir=os.environ.get('GCNLLR_TEST_TEMP'))
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.framework, self.work = self.root / 'framework', self.root / 'work'
        for name in tool.TOOLS:
            put(self.framework / 'tools' / name, ('fixture producer ' + name).encode())
        put(self.framework / 'donors.lock.json', b'fixture locks')
        self.disc = put(self.root / 'original.iso', b'original disc')
        self.bios = self.root / 'bios'
        for name, size in (('ipl.bin', 0x200000), ('dsp_rom.bin', 8192), ('dsp_coef.bin', 4096)):
            put(self.bios / name, bytes(size))
        self.profile = self.root / 'title.json'
        tool.write(self.profile, dict(disc_id='GZLE01', revision=0, disc_sha256=tool.sha(self.disc),
                   dol_sha256=__import__('hashlib').sha256(b'original DOL').hexdigest(), framework_commit='a' * 40))
        self.args = types.SimpleNamespace(framework=self.framework, work_root=self.work, profile=self.profile,
            bios=self.bios, disc=self.disc, jobs=1, graphics='aurora', dsp='hle', dsp_aot_dir=None, memory_mode='guarded', gx_copies='eager', scheduler='immediate',
            memory_cache='visible', sdk='hle', title_math=False,
            max_regions=6, probe_seconds=60, probe_timeout=600)
        FlowBoundary.instances = []
        FlowBoundary.scenario = [0x00305014, 0x812fff84, None]
        FlowBoundary.tamper = None

    def test_relative_runtime_closure_survives_relocation_and_still_checks_dlls(self):
        bundle = self.root / 'unpacked'
        exe = put(bundle / 'runtime/game.exe', b'host fixture')
        dll = put(exe.parent / 'SDL3.dll', b'library fixture')
        module = put(exe.parent / 'bios.dll', b'module fixture')
        tool.write(bundle / 'receipts/host.json', {
            'executable': '../runtime/game.exe', 'sha256': tool.sha(exe),
            'runtime_libraries': {'SDL3.dll': tool.sha(dll)},
            'firmware': {'identity': {'ipl': tool.sha(self.bios / 'ipl.bin')}}})
        tool.write(bundle / 'receipts/module.json', {
            'module': '../runtime/bios.dll', 'sha256': tool.sha(module)})
        relocated = self.root / 'moved game'
        # Both exact paths are owned fixtures below the same temporary root.
        bundle.relative_to(self.root)
        relocated.relative_to(self.root)
        bundle.rename(relocated)
        previous_directory = Path.cwd()
        try:
            os.chdir(self.framework)
            result = tool.closure(relocated / 'receipts/host.json',
                relocated / 'receipts/module.json', self.bios, self.disc)
        finally:
            os.chdir(previous_directory)
        self.assertEqual(Path(result['executable']['path']), relocated / 'runtime/game.exe')
        self.assertEqual(Path(result['module']['path']), relocated / 'runtime/bios.dll')
        put(relocated / 'runtime/SDL3.dll', b'changed library')
        with self.assertRaisesRegex(ValueError, 'Runtime library changed'):
            tool.closure(relocated / 'receipts/host.json',
                relocated / 'receipts/module.json', self.bios, self.disc)

    def flow(self):
        # Exercise the exact git commands/clean-pin guard while substituting
        # only git's external replies (no private checkout/source edits).
        with patch.object(tool.subprocess, 'check_output', side_effect=lambda argv, **kw:
                          'a' * 40 + '\n' if 'rev-parse' in argv else ''):
            return tool.build(self.args, FlowBoundary)

    def test_cold_real_control_flow_and_explicit_native_capture_chain(self):
        result = self.flow()
        self.assertEqual(result['status'], 'candidate')
        self.assertFalse(result['accepted'])
        b = FlowBoundary.instances[0]
        names = [c[0] for c in b.commands]
        self.assertEqual(names.count('native_build.py'), 1)
        self.assertEqual(names.count('native_rels.py'), 1)
        self.assertEqual(names.count('recompcore_build.py'), 3)
        prepare = next(c for c in b.commands if c[0] == 'native_build.py')
        self.assertIn('--prepare-only', prepare)
        self.assertNotIn('--source-only', prepare)
        rel = next(c for c in b.commands if c[0] == 'native_rels.py')
        self.assertEqual(Path(rel[rel.index('--files') + 1]), self.work / 'native/source-build/game')
        self.assertIn('--dol-adaptation', rel)
        self.assertNotIn('--build-only', rel)
        self.assertNotIn('--refresh-memory', rel)
        app = [c for c in b.commands if c[0] == 'recompcore_apploader.py']
        self.assertEqual([c.count('--region-capture') for c in app], [0, 1, 2])
        self.assertNotIn('--physical-page', ' '.join(' '.join(c) for c in b.commands))
        first = tool.read(Path(result['probes'][0]['path']))
        self.assertEqual(first['summary']['native_misses'], 1)
        self.assertEqual(first['region']['start'], 0x00305000)
        self.assertEqual(tool.sha(first['identity']['module_receipt']['path']), first['identity']['module_receipt']['sha256'])
        self.assertTrue((Path(result['probes'][0]['path']).parent / 'host-build.json').is_file())
        # Exact old observed receipt is retained even after the host changes.
        old = tool.read(Path(result['probes'][0]['path']).parent / 'host-build.json')
        new = tool.read(result['host_receipt']['path'])
        self.assertNotEqual(old['sha256'], new['sha256'])
        for row in result['probes']:
            command = tool.read(row['path'])['command']
            for flag in ('--boot', '--module', '--disc', '--hidden', '--mute'):
                self.assertIn(flag, command)
            self.assertFalse(any('postdma.bin' in a or 'lowmem.bin' in a for a in command))

    def test_resident_group_requires_observing_cpu_and_renderer_before_generation(self):
        self.args.gx_copies = 'resident'
        for memory, graphics in (('eager', 'aurora'), ('guarded', 'software')):
            self.args.memory_mode, self.args.graphics = memory, graphics
            with self.subTest(memory=memory, graphics=graphics):
                with self.assertRaisesRegex(ValueError, 'requires guarded CPU memory and Aurora'):
                    self.flow()
                self.assertEqual(FlowBoundary.instances, [])

    def test_resident_lagged_group_reaches_each_host_rebuild_and_receipt(self):
        self.args.gx_copies, self.args.scheduler = 'resident', 'lagged'
        result = self.flow()
        self.assertEqual(result['inputs']['providers'], dict(cpu_memory='guarded', graphics='aurora',
            gpu_copies='resident',copy_owner='whole',gx_submission='segmented',gx_completion='physical', scheduler='lagged', native_rel='checked', dsp='hle',
            memory_cache='visible', sdk='hle', title_math=False,service_stack='coupled',render_pipeline='retail',vertex_preparation='planned',firmware_sampler='reference',gx_worker='synchronous',firmware_blocks='reference',firmware_services='original',firmware_timing='strict',firmware_access='checked',firmware_cpu='reference'))
        for command in FlowBoundary.instances[0].commands:
            if command[0] == 'recompcore_build.py':
                self.assertEqual(command[command.index('--gx-copies') + 1], 'resident')
                self.assertEqual(command[command.index('--scheduler') + 1], 'lagged')

    def test_streamed_group_rejects_unobserved_cpu_before_generation(self):
        self.args.gx_copies='streamed';self.args.memory_mode='eager'
        with self.assertRaisesRegex(ValueError,'requires guarded CPU memory and Aurora'):
            self.flow()
        self.assertEqual(FlowBoundary.instances,[])

    def test_independent_streamed_group_reaches_build_and_receipt(self):
        self.args.service_stack='independent';self.args.gx_copies='streamed';self.args.gx_worker='synchronous';self.args.firmware_blocks='prepared';self.args.firmware_services='sdk'
        result=self.flow()
        self.assertEqual(result['inputs']['providers']['service_stack'],'independent')
        self.assertEqual(result['inputs']['providers']['gpu_copies'],'streamed')
        self.assertEqual(result['inputs']['providers']['gx_worker'],'synchronous')
        self.assertEqual(result['inputs']['providers']['firmware_blocks'],'prepared')
        self.assertEqual(result['inputs']['providers']['firmware_services'],'sdk')
        for command in FlowBoundary.instances[0].commands:
            if command[0]=='recompcore_build.py':
                self.assertEqual(command[command.index('--service-stack')+1],'independent')
                self.assertEqual(command[command.index('--gx-copies')+1],'streamed')
                self.assertEqual(command[command.index('--gx-worker')+1],'synchronous')
                self.assertEqual(command[command.index('--firmware-blocks')+1],'prepared')
                self.assertEqual(command[command.index('--firmware-services')+1],'sdk')

    def test_native_video_group_reaches_host_and_receipt(self):
        self.args.service_stack='native-video'
        result=self.flow()
        self.assertEqual(result['inputs']['providers']['service_stack'],'native-video')
        commands=[c for c in FlowBoundary.instances[0].commands if c[0]=='recompcore_build.py']
        self.assertTrue(commands)
        for command in commands:self.assertEqual(command[command.index('--service-stack')+1],'native-video')

    def test_actual_module_and_host_receipts_must_match_requested_group(self):
        for tamper, message in (('module-memory', 'CPU memory policy'), ('host-providers', 'host providers')):
            with self.subTest(tamper=tamper):
                # Each attempt uses its own fresh output, as the real workflow requires.
                self.args.work_root = self.root / ('work-' + tamper)
                FlowBoundary.tamper = tamper
                with self.assertRaisesRegex(ValueError, message):
                    self.flow()

    def test_shared_firmware_module_is_built_once_and_used_by_real_probe_boundary(self):
        self.args.firmware_cpu='module';self.args.firmware_services='sdk'
        result=self.flow();commands=FlowBoundary.instances[0].commands
        rel=next(row for row in commands if row[0]=='native_rels.py')
        self.assertNotIn('--build-directory',rel)
        self.assertEqual(sum(row[0]=='firmware_module_build.py' for row in commands),1)
        self.assertEqual(result['module_receipt']['path'],str(self.work/'recompcore-system/firmware-module/built.json'))
        for row in commands:
            if row[0]=='recompcore_build.py':self.assertEqual(row[row.index('--firmware-cpu')+1],'module')
        self.assertEqual(result['inputs']['providers']['firmware_cpu'],'module')

    def test_wrong_shared_module_memory_policy_rejected_before_native_probes(self):
        self.args.firmware_cpu='module';FlowBoundary.tamper='firmware-module-memory'
        with self.assertRaisesRegex(ValueError,'firmware module differs'):self.flow()
        self.assertEqual(FlowBoundary.instances[0].built,0)

    def test_lean_native_module_uses_the_normal_producer_and_host_identity(self):
        self.args.firmware_cpu='module';self.args.firmware_services='sdk';self.args.firmware_blocks='lean'
        result=self.flow();commands=FlowBoundary.instances[0].commands
        module=next(c for c in commands if c[0]=='firmware_module_build.py')
        self.assertEqual(module[module.index('--blocks')+1],'lean')
        self.assertEqual(result['inputs']['providers']['firmware_blocks'],'lean')
        for c in commands:
            if c[0]=='recompcore_build.py':self.assertEqual(c[c.index('--firmware-blocks')+1],'lean')

    def test_observed_lean_memory_uses_the_module_producer(self):
        self.args.firmware_cpu='module';self.args.firmware_blocks='lean-memory'
        result=self.flow();commands=FlowBoundary.instances[0].commands
        module=next(c for c in commands if c[0]=='firmware_module_build.py')
        self.assertEqual(module[module.index('--blocks')+1],'lean-memory')
        self.assertEqual(result['inputs']['providers']['firmware_blocks'],'lean-memory')
        for c in commands:
            if c[0]=='recompcore_build.py':self.assertEqual(c[c.index('--firmware-blocks')+1],'lean-memory')

    def test_exact_pin_and_clean_tree_reject_before_any_producer(self):
        for replies in (['b' * 40, ''], ['a' * 40, ' M tools/native_title.py\n']):
            with self.subTest(replies=replies), patch.object(tool.subprocess, 'check_output', side_effect=replies):
                with self.assertRaisesRegex(ValueError, 'clean pinned'):
                    tool.build(self.args, FlowBoundary)
        self.assertEqual(FlowBoundary.instances, [])
        self.assertFalse(self.work.exists())

    def test_composed_group_selects_owner_translation_and_observed_memory(self):
        self.args.gx_copies='composed';self.args.gx_worker='threaded'
        result=self.flow()
        self.assertEqual(result['inputs']['providers']['gpu_copies'],'composed')
        self.assertEqual(result['inputs']['providers']['copy_owner'],'sliced')
        self.assertEqual(result['inputs']['providers']['gx_worker'],'synchronous')
        for command in FlowBoundary.instances[0].commands:
            if command[0]=='recompcore_build.py':
                self.assertEqual(command[command.index('--gx-copies')+1],'composed')
                self.assertEqual(command[command.index('--gx-worker')+1],'synchronous')
        self.args.work_root=self.root/'unobserved';self.args.memory_mode='eager'
        with self.assertRaisesRegex(ValueError,'requires guarded CPU memory and Aurora'):self.flow()
        self.assertFalse(self.args.work_root.exists())

    def test_whole_copy_floor_keeps_composed_graphics(self):
        self.args.gx_copies='composed';self.args.copy_owner='whole'
        result=self.flow();providers=result['inputs']['providers']
        self.assertEqual(providers['copy_owner'],'whole')
        self.assertEqual(providers['gpu_copies'],'composed')
        self.assertEqual(providers['graphics'],'aurora')
        for command in FlowBoundary.instances[0].commands:
            if command[0]=='recompcore_build.py':
                self.assertEqual(command[command.index('--copy-owner')+1],'whole')

    def test_batched_submission_keeps_whole_copy_floor(self):
        self.args.gx_copies='composed';self.args.copy_owner='whole';self.args.gx_submission='batched'
        providers=self.flow()['inputs']['providers']
        self.assertEqual(providers['copy_owner'],'whole')
        self.assertEqual(providers['gx_submission'],'batched')
        for command in FlowBoundary.instances[0].commands:
            if command[0]=='recompcore_build.py':
                self.assertEqual(command[command.index('--gx-submission')+1],'batched')

    def test_batched_submission_requires_composed_ownership(self):
        self.args.gx_submission='batched';self.args.gx_copies='eager'
        with self.assertRaisesRegex(ValueError,'submission requires composed graphics'):self.flow()

    def test_queued_submission_and_native_spans_use_normal_workflow(self):
        self.args.gx_copies='composed';self.args.copy_owner='whole';self.args.gx_submission='queued'
        self.args.firmware_services='sdk';self.args.firmware_access='spans'
        providers=self.flow()['inputs']['providers']
        self.assertEqual(providers['copy_owner'],'whole')
        self.assertEqual(providers['gx_submission'],'queued')
        self.assertEqual(providers['firmware_access'],'spans')
        for command in FlowBoundary.instances[0].commands:
            if command[0]=='recompcore_build.py':
                self.assertEqual(command[command.index('--gx-submission')+1],'queued')
                self.assertEqual(command[command.index('--firmware-access')+1],'spans')

    def test_native_spans_require_the_native_service_group(self):
        self.args.firmware_access='spans'
        with self.assertRaisesRegex(ValueError,'require native SDK'):self.flow()

    def test_owned_completion_keeps_other_provider_choices(self):
        self.args.gx_copies='composed';self.args.copy_owner='whole'
        self.args.gx_submission='queued';self.args.gx_completion='owned'
        providers=self.flow()['inputs']['providers']
        self.assertEqual(providers['gx_completion'],'owned')
        self.assertEqual(providers['copy_owner'],'whole')
        for command in FlowBoundary.instances[0].commands:
            if command[0]=='recompcore_build.py':
                self.assertEqual(command[command.index('--gx-completion')+1],'owned')

    def test_owned_completion_requires_observed_graphics(self):
        self.args.gx_completion='owned'
        with self.assertRaisesRegex(ValueError,'Owned completion requires composed graphics'):self.flow()

    def test_sliced_owner_rejects_an_incompatible_copy_group(self):
        self.args.copy_owner='sliced';self.args.gx_copies='eager'
        with self.assertRaisesRegex(ValueError,'requires composed'):self.flow()

    def test_disc_and_existing_output_rejected_without_generating(self):
        put(self.disc, b'wrong revision')
        with self.assertRaisesRegex(ValueError, 'Disc differs'):
            self.flow()
        put(self.disc, b'original disc')
        put(self.work / 'reference/ipl.json', b'historical receipt')
        with self.assertRaisesRegex(ValueError, 'fresh cold output'):
            self.flow()
        self.assertEqual(FlowBoundary.instances, [])

    def test_prepared_receipt_cannot_claim_prebuilt_app(self):
        FlowBoundary.tamper = 'full-build'
        with self.assertRaisesRegex(ValueError, 'source-only prepared'):
            self.flow()
        self.assertEqual(tool.read(self.work / 'integrated-title/build.json')['status'], 'failed')
        self.assertEqual(len(FlowBoundary.instances[0].commands), 1)

    def test_actual_native_probe_runtime_and_disc_mutation_rejected(self):
        for kind in ('library-during-run', 'disc-during-run'):
            with self.subTest(kind=kind):
                FlowBoundary.tamper = kind
                with self.assertRaises(ValueError):
                    self.flow()
                receipt = tool.read(self.work / 'integrated-title/probes/000/result.json')
                self.assertIsNone(receipt['summary'])
                self.assertIsNotNone(receipt['failure'])
                self.assertFalse(tool.read(self.work / 'integrated-title/build.json')['accepted'])
                # A fresh fixture, preserving this failure until cleanup.
                self.work = self.root / ('work-' + kind)
                self.args.work_root = self.work
                put(self.disc, b'original disc')

    def test_repeated_region_and_discovery_bound_fail_honestly(self):
        FlowBoundary.scenario = [0x00305014, 0x00305020]
        with self.assertRaisesRegex(ValueError, 'Repeated/conflicting'):
            self.flow()
        self.assertEqual(tool.read(self.work / 'integrated-title/build.json')['status'], 'failed')
        self.work = self.root / 'bounded'
        self.args.work_root, self.args.max_regions = self.work, 1
        FlowBoundary.scenario = [0x00305014, 0x812fff84]
        with self.assertRaisesRegex(ValueError, 'discovery limit'):
            self.flow()
        self.assertEqual(len(tool.read(self.work / 'integrated-title/build.json')['probes']), 2)

    def test_sealed_capture_cannot_change_before_next_native_generation(self):
        FlowBoundary.tamper = 'captured-log-after-run'
        with self.assertRaisesRegex(ValueError, 'Sealed native capture log changed'):
            self.flow()
        self.assertEqual(sum(c[0] == 'recompcore_apploader.py' for c in FlowBoundary.instances[0].commands), 1)
        self.assertFalse(tool.read(self.work / 'integrated-title/build.json')['accepted'])

    def test_bootstrap_never_consumes_existing_reference_receipt(self):
        put(self.work / 'reference/ipl.json', b'historical proof')
        boundary = tool.Boundary.__new__(tool.Boundary)
        boundary.work = self.work
        with self.assertRaisesRegex(ValueError, 'never a historical stamp'):
            boundary.bootstrap(self.bios)

    def test_capture_guards_native_only_real_dma_bounds_and_live_rel(self):
        positive = log_text(0x305014)
        summary, region = tool.inspect_log(positive, 1)
        self.assertEqual(region['start'], 0x305000)
        zero, lowmem = tool.inspect_log(log_text(0), 1)
        self.assertEqual((zero['pc'], lowmem['start'], lowmem['size']), (0, 0, 0x3000))
        mutations = [positive.replace('"cpu_interpreter_instructions": 0', '"cpu_interpreter_instructions": 1'),
                     positive.replace('"unsupported_io": 0', '"unsupported_io": 1'),
                     positive.replace('"native_misses": 1', '"native_misses": 2'),
                     positive.replace('matches-original=1', 'matches-original=0'),
                     positive.replace('address=00305000', 'address=00306000'),
                     positive.replace('interpreter=0 misses=0', 'interpreter=2 misses=0'),
                     positive.replace('provider=1 failed=0', 'provider=3 failed=0')]
        for text in mutations:
            with self.subTest(text=text[:200]), self.assertRaises(ValueError):
                tool.inspect_log(text, 1)
        with self.assertRaises(ValueError):
            tool.inspect_log(log_text(rel=False), 0)
        with self.assertRaises(ValueError):
            tool.inspect_log(log_text(), 1)

    def test_source_checkout_cannot_be_used_as_output(self):
        self.args.work_root = self.framework / 'build-output'
        with self.assertRaisesRegex(ValueError, 'outside the clean framework'):
            self.flow()
        self.assertFalse(FlowBoundary.instances)

    def test_overlap_or_section_limit_does_not_replace_old_capture(self):
        regions = []
        with self.assertRaisesRegex(ValueError, 'original apploader'):
            tool.add_region(regions, dict(start=0x81200000, size=4096), 4)
        for number in range(6):
            tool.add_region(regions, dict(start=number * 4096, size=4096), 4)
        with self.assertRaisesRegex(ValueError, 'at most six'):
            tool.add_region(regions, dict(start=0x100000, size=4096), 4)
        self.assertEqual(len(regions), 6)

    def test_failed_outer_timeout_retains_no_success_summary(self):
        self.flow()
        b = FlowBoundary.instances[0]
        native = tool.Boundary.__new__(tool.Boundary)
        native.work, native.env = self.work, {}
        with patch.object(tool.subprocess, 'run', side_effect=subprocess.TimeoutExpired(['native.exe'], 1)):
            with self.assertRaises(subprocess.TimeoutExpired):
                native.probe(self.work / 'recompcore-system/native-build.json', self.work / 'recompcore-system/rels/built.json',
                             self.bios, self.disc, 99, 60, 1)
        failure = tool.read(self.work / 'integrated-title/probes/099/result.json')
        self.assertIsNone(failure['summary'])
        self.assertIsNone(failure['exit_code'])
        self.assertIn('TimeoutExpired', failure['failure'])


    def test_rel_provider_reaches_each_actual_host_request_and_receipt(self):
        self.args.native_rel = 'observed'
        result = self.flow()
        self.assertEqual(result['inputs']['providers']['native_rel'], 'observed')
        hosts = [c for c in FlowBoundary.instances[0].commands if c[0] == 'recompcore_build.py']
        self.assertEqual(len(hosts), 3)
        for command in hosts:
            self.assertEqual(command[command.index('--native-rel') + 1], 'observed')

    def test_unknown_rel_provider_rejected_before_any_generation(self):
        self.args.native_rel = 'invented-provider'
        with self.assertRaisesRegex(ValueError, 'provider selection'):
            self.flow()
        self.assertEqual(FlowBoundary.instances, [])

    def built_checkpoint(self):
        self.args.firmware_cpu='module'
        put(self.framework/'tools/native_title.py',b'original Windows producer\r\n')
        FlowBoundary.tamper='host-providers'
        with self.assertRaisesRegex(ValueError,'Built host providers differ'):
            self.flow()
        old_tool=(self.framework/'tools/native_title.py').read_bytes()
        snapshot=put(self.root/'original-profile.json',self.profile.read_bytes())
        host=self.work/'recompcore-system/native-build.json'
        receipt=tool.read(host);receipt['configuration']['scheduler']='immediate';tool.write(host,receipt)
        profile=tool.read(self.profile);profile['framework_commit']='b'*40;tool.write(self.profile,profile)
        put(self.framework/'tools/native_title.py',b'corrected orchestration only')
        self.args.resume_built_from=snapshot
        FlowBoundary.tamper=None;FlowBoundary.scenario=[None]
        def git(argv,**kwargs):
            if 'diff' in argv:return 'tools/native_title.py\ntests/test_native_title.py\n'
            if 'show' in argv:return old_tool.replace(b'\r\n',b'\n')
            raise AssertionError(argv)
        return git

    def test_built_continuation_reuses_only_verified_artifacts_then_runs_real_probe_flow(self):
        git=self.built_checkpoint()
        with patch.object(tool,'checked_checkout',return_value='b'*40), \
                patch.object(tool.subprocess,'check_output',side_effect=git):
            result=tool.build(self.args,FlowBoundary)
        self.assertEqual(result['status'],'candidate');self.assertFalse(result['accepted'])
        commands=FlowBoundary.instances[-1].commands
        self.assertEqual([c[0] for c in commands],['recompcore_apploader.py','recompcore_build.py'])
        self.assertEqual(len(result['probes']),1)
        self.assertEqual(tool.read(result['continuation']['prior_build']['path'])['status'],'failed')

    def test_built_continuation_rejects_changed_compiled_sources(self):
        self.built_checkpoint()
        with patch.object(tool,'checked_checkout',return_value='b'*40), \
                patch.object(tool.subprocess,'check_output',return_value='src/recompcore/machine.c\n'):
            with self.assertRaisesRegex(ValueError,'compiled runtime sources'):
                tool.build(self.args,FlowBoundary)

    def test_built_continuation_rejects_changed_receipt(self):
        git=self.built_checkpoint()
        put(self.work/'recompcore-system/firmware-module/built.json',b'changed receipt')
        with patch.object(tool,'checked_checkout',return_value='b'*40), \
                patch.object(tool.subprocess,'check_output',side_effect=git):
            with self.assertRaisesRegex(ValueError,'built-stage receipt changed'):
                tool.build(self.args,FlowBoundary)


if __name__ == '__main__':
    unittest.main()
