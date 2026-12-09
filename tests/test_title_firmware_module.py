# SPDX-License-Identifier: MIT
"""firmware_cpu=module: the shared title build derives, reuses and verifies the BIOS CPU module."""
import hashlib
import json
from pathlib import Path
import sys
import tempfile
import unittest
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import title_build


def keywords(**values):
    base = {'firmware_cpu': 'module', 'firmware_services': 'module-native', 'firmware_blocks': 'behaviour'}
    base.update(values)
    return base


class FirmwareModuleSelection(unittest.TestCase):
    def test_options_follow_the_declared_firmware_selections(self):
        self.assertIsNone(title_build.firmware_module_options(keywords(firmware_cpu='reference')))
        self.assertEqual(title_build.firmware_module_options(keywords()),
                         {'blocks': 'behaviour', 'native_gx_inline': True, 'local_services': True})
        self.assertEqual(title_build.firmware_module_options(keywords(firmware_services='native-gx-inline', firmware_blocks='lean')),
                         {'blocks': 'lean', 'native_gx_inline': True, 'local_services': False})
        self.assertEqual(title_build.firmware_module_options(keywords(firmware_services='sdk', firmware_blocks='reference')),
                         {'blocks': 'reference', 'native_gx_inline': False, 'local_services': False})

    def test_module_needs_the_complete_firmware_generation(self):
        import recompcore_build
        original = recompcore_build.firmware_identity
        try:
            recompcore_build.firmware_identity = lambda path: {'stage': 'rom-sections'}
            with self.assertRaisesRegex(ValueError, 'complete firmware generation'):
                title_build.require_complete_firmware(Path('generated'))
            recompcore_build.firmware_identity = lambda path: {'stage': 'complete'}
            title_build.require_complete_firmware(Path('generated'))
        finally:
            recompcore_build.firmware_identity = original

    def _module(self, root, configuration):
        binary = root / 'gcnllr-bios-cpu.dll'
        binary.write_bytes(b'module')
        source = root / 'source.c'
        source.write_text('int x;')
        preparation = root / 'preparation.json'
        preparation.write_text(json.dumps({'local_services': None}))
        sha = lambda path: hashlib.sha256(path.read_bytes()).hexdigest()
        built = root / 'built.json'
        built.write_text(json.dumps({
            'module': str(binary), 'sha256': sha(binary), 'configuration': configuration,
            'source_inputs': {str(source): sha(source)}, 'firmware': {'inputs': {}, 'outputs': {}},
            'preparation': {'path': str(preparation), 'sha256': sha(preparation)}}))
        return built, source

    def test_reuse_only_while_inputs_and_selection_match(self):
        options = {'blocks': 'behaviour', 'native_gx_inline': True, 'local_services': True}
        configuration = {'firmware_cpu': 'module', 'firmware_blocks': 'behaviour',
                         'native_gx_inline': True, 'local_services': True}
        with tempfile.TemporaryDirectory() as directory:
            built, source = self._module(Path(directory), configuration)
            self.assertTrue(title_build._module_current(built, options))
            self.assertFalse(title_build._module_current(built, {**options, 'blocks': 'lean'}))
            source.write_text('int y;')
            self.assertFalse(title_build._module_current(built, options))

    def test_verification_refuses_a_module_or_host_that_differs(self):
        options = {'blocks': 'behaviour', 'native_gx_inline': True, 'local_services': True}
        configuration = {'firmware_cpu': 'module', 'firmware_blocks': 'behaviour',
                         'native_gx_inline': True, 'local_services': True}
        host = {'configuration': {'firmware_cpu': 'module', 'firmware_blocks': 'behaviour'}}
        exports = set(title_build.MODULE_EXPORTS) | {'gcnllr_firmware_services_v1'}
        original = title_build.module_exports
        self.addCleanup(setattr, title_build, 'module_exports', original)
        title_build.module_exports = lambda binary: exports
        with tempfile.TemporaryDirectory() as directory:
            built, _ = self._module(Path(directory), configuration)
            result = title_build.verify_firmware_module(built, options, host)
            title_build.module_exports = lambda binary: exports - {'gcnllr_firmware_services_v1'}
            with self.assertRaisesRegex(ValueError, 'gcnllr_firmware_services_v1'):
                title_build.verify_firmware_module(built, options, host)
            title_build.module_exports = lambda binary: exports
            self.assertEqual(result['firmware_blocks'], 'behaviour')
            self.assertTrue(result['local_services'])
            with self.assertRaises(ValueError):
                title_build.verify_firmware_module(built, {**options, 'local_services': False}, host)
            with self.assertRaises(ValueError):
                title_build.verify_firmware_module(built, options, {'configuration': {'firmware_cpu': 'reference'}})
            Path(json.loads(built.read_text())['module']).write_bytes(b'changed')
            with self.assertRaises(ValueError):
                title_build.verify_firmware_module(built, options, host)


class ResetCapture(unittest.TestCase):
    def test_headless_environment(self):
        import reference_build
        env = reference_build.headless_capture_environment({'PATH': 'p', 'GCN_DEBUG_PORT': '9000', 'GCN_WINDOW': '1',
            'GCN_AUDIO': '1', 'GCN_SNAPSHOT_SAVE': 'x', 'SDL_AUDIODRIVER': 'wasapi', 'GCN_THROTTLE': '1'})
        self.assertEqual(env, {'PATH': 'p', 'GCN_WINDOW': '0', 'GCN_AUDIO': '0', 'GCN_GX_BACKEND': 'software'})

    def test_capture_requires_its_completion_line(self):
        import reference_build
        with tempfile.TemporaryDirectory() as directory:
            log = Path(directory) / 'run.log'
            log.write_text('--- stopped ---\n  reason      : block budget reached\n')
            with self.assertRaisesRegex(ValueError, 'system-call vector installation'):
                reference_build.require_stop(log, reference_build.VECTORS_STOP, 'system-call vector installation')
            log.write_text(reference_build.VECTORS_STOP + ' (blocks=12288)\n')
            reference_build.require_stop(log, reference_build.VECTORS_STOP, 'system-call vector installation')


if __name__ == '__main__':
    unittest.main()
