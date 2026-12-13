# SPDX-License-Identifier: MIT
"""GPU-owned EFB copies are the Aurora default on every build path; the eager
floor and every other copy provider stay explicit selections."""
import os
from pathlib import Path
import sys
import types
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
import common
import native_title
import recompcore_build
import title_selections


class Reached(Exception):
    """Validation passed; build() reached its first input read."""


def validate(**keywords):
    """Run build()'s selection validation only: stop at the first firmware read."""
    with patch.dict(os.environ, {}, clear=False), \
         patch.object(recompcore_build, 'resolve_object_cache', return_value=None), \
         patch.object(recompcore_build, 'firmware_identity', side_effect=Reached):
        recompcore_build.build(Path('unused-work'), Path('unused-firmware'), **keywords)


class Resolution(unittest.TestCase):
    def test_aurora_auto_is_gpu_owned_textures(self):
        self.assertEqual(common.resolve_gx_copies('aurora'), ('gpu-owned', 'default'))
        self.assertEqual(common.default_gx_copy_mode('aurora'), 'gpu-owned')

    def test_selections_requiring_eager_copies_resolve_auto_to_the_floor(self):
        for context in ({'direct_display_copy': True}, {'game_state': True}, {'cpu_memory': 'eager'}):
            self.assertEqual(common.resolve_gx_copies('aurora', **context), ('eager', 'default'), context)
        self.assertEqual(common.resolve_gx_copies('software'), ('eager', 'default'))

    def test_explicit_choice_is_never_replaced(self):
        for mode in common.GX_COPY_MODES:
            self.assertEqual(common.resolve_gx_copies('aurora', mode, game_state=True), (mode, 'selected'))
        with self.assertRaises(ValueError):
            common.resolve_gx_copies('aurora', 'bogus')

    def test_provider_switches(self):
        owned = recompcore_build.copy_ownership()
        self.assertEqual((owned['mode'], owned['source']), ('gpu-owned', 'default'))
        self.assertTrue(owned['gpu_owned_display'] and owned['gpu_owned_textures'])
        self.assertFalse(owned['streamed_copies'] or owned['composed_scanout'])
        display = recompcore_build.copy_ownership('aurora', 'gpu-owned-display')
        self.assertTrue(display['gpu_owned_display'])
        self.assertFalse(display['gpu_owned_textures'])
        self.assertEqual(display['source'], 'selected')
        eager = recompcore_build.copy_ownership('aurora', 'eager')
        self.assertFalse(any(eager[key] for key in ('resident_xfb', 'streamed_copies', 'composed_scanout',
                                                    'gpu_owned_display', 'gpu_owned_textures')))
        self.assertEqual(recompcore_build.copy_ownership('aurora', direct_display_copy=True)['mode'], 'eager')


class HostBuild(unittest.TestCase):
    def test_cli_forwards_auto_and_explicit_choices(self):
        parser = recompcore_build.add_selection_arguments(__import__('argparse').ArgumentParser())
        self.assertEqual(recompcore_build.selection_keywords(parser.parse_args([]))['gx_copies'], 'auto')
        for mode in ('eager', 'gpu-owned-display', 'gpu-owned'):
            keywords = recompcore_build.selection_keywords(parser.parse_args(['--gx-copies', mode]))
            self.assertEqual(keywords['gx_copies'], mode)
        for retired in ('resident_xfb', 'streamed_copies', 'composed_scanout', 'gpu_owned_display', 'gpu_owned_textures'):
            self.assertNotIn(retired, recompcore_build.selection_keywords(parser.parse_args([])))

    def test_default_and_eager_floor_both_validate(self):
        for keywords in ({}, {'gx_copies': 'eager'}, {'gx_copies': 'gpu-owned-display'},
                         {'gpu_frame_packets': True}, {'gpu_frame_packets': True, 'gx_one_copy': True},
                         {'direct_display_copy': True}, {'graphics': 'software'},
                         {'game_state': True, 'render_pipeline': 'packet'}):
            with self.subTest(keywords), self.assertRaises(Reached):
                validate(**keywords)

    def test_explicit_conflicts_fail_loudly(self):
        cases = (({'graphics': 'software', 'gx_copies': 'gpu-owned'}, 'GPU-owned display requires'),
                 ({'direct_display_copy': True, 'gx_copies': 'gpu-owned'}, 'GPU-owned display requires'),
                 ({'game_state': True, 'gx_copies': 'gpu-owned'}, 'Game checkpoints require eager copies'),
                 ({'game_state': True, 'gx_copies': 'gpu-owned-display'}, 'Game checkpoints require eager copies'),
                 ({'gpu_frame_packets': True, 'gx_copies': 'gpu-owned-display'}, 'Single frame packets'),
                 ({'gpu_frame_packets': True, 'gx_copies': 'eager'}, 'Single frame packets'))
        for keywords, message in cases:
            with self.subTest(keywords), self.assertRaisesRegex(ValueError, message):
                validate(**keywords)


class BlockNative(unittest.TestCase):
    def args(self, **values):
        base = dict(graphics='aurora', gx_copies='auto', memory_mode='guarded', scheduler='immediate', dsp='hle',
                    memory_cache='visible', sdk='hle', title_math=False)
        base.update(values)
        return types.SimpleNamespace(**base)

    def test_auto_is_gpu_owned_and_forwarded_as_auto(self):
        a = self.args()
        providers = native_title.provider_selection(a)
        self.assertEqual((providers['gpu_copies'], providers['gx_copies_source']), ('gpu-owned', 'default'))
        self.assertEqual((providers['gx_submission'], providers['copy_owner'], providers['gx_worker']),
                         ('queued', 'sliced', 'synchronous'))
        self.assertEqual(a.gx_copies, 'auto')
        self.assertEqual(native_title.forwarded_gx_copies(a, providers), 'auto')
        self.assertNotIn('gx_copies_source', native_title.host_configuration(providers))

    def test_eager_cpu_memory_resolves_and_forwards_the_floor(self):
        a = self.args(memory_mode='eager')
        providers = native_title.provider_selection(a)
        self.assertEqual((providers['gpu_copies'], providers['gx_copies_source']), ('eager', 'default'))
        self.assertEqual(native_title.forwarded_gx_copies(a, providers), 'eager')
        with self.assertRaisesRegex(ValueError, 'guarded CPU memory'):
            native_title.provider_selection(self.args(memory_mode='eager', gx_copies='gpu-owned'))

    def test_explicit_display_only_group_remains_selectable(self):
        a = self.args(gx_copies='gpu-owned-display')
        providers = native_title.provider_selection(a)
        self.assertEqual((providers['gpu_copies'], providers['gx_copies_source']), ('gpu-owned-display', 'selected'))
        self.assertEqual(native_title.forwarded_gx_copies(a, providers), 'gpu-owned-display')
        parser = native_title.parser()
        self.assertEqual(parser.parse_args(['--work-root', 'w', '--disc', 'd', '--bios', 'b', '--framework', 'f',
                                            '--profile', 'p', '--gx-copies', 'gpu-owned']).gx_copies, 'gpu-owned')


class TitleReceipt(unittest.TestCase):
    def host(self, mode, source):
        return {'configuration': {'gpu_copies': mode, 'gx_copies_source': source}}

    def test_undeclared_title_records_the_engine_default(self):
        self.assertEqual(title_selections.host_keywords({})['gx_copies'], 'auto')
        host = self.host('gpu-owned', 'default')
        receipt = title_selections.receipt({}, title_selections.verify({}, host), {}, None, host)
        self.assertEqual(receipt['resolved']['gx_copies'],
                         {'value': 'gpu-owned', 'source': 'default', 'host_source': 'default'})

    def test_declared_and_overridden_selections_record_their_origin(self):
        host = self.host('gpu-owned-display', 'selected')
        declared = {'gx_copies': 'gpu-owned-display'}
        honoured = title_selections.verify(declared, host)
        self.assertEqual(honoured, {'gx_copies': 'gpu-owned-display'})
        self.assertEqual(title_selections.receipt(declared, honoured, {}, None, host)['resolved']['gx_copies']['source'],
                         'declared')
        override = title_selections.receipt({}, honoured, {}, declared, host)
        self.assertEqual(override['resolved']['gx_copies']['source'], 'override')
        self.assertEqual(override['overrides'], declared)

    def test_a_declaration_the_build_did_not_honour_fails(self):
        with self.assertRaisesRegex(ValueError, 'gx_copies declared'):
            title_selections.verify({'gx_copies': 'gpu-owned-display'}, self.host('gpu-owned', 'default'))


if __name__ == '__main__':
    unittest.main()
