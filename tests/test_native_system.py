# SPDX-License-Identifier: MIT
import sys
from pathlib import Path
import unittest
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from native_system import resolve_system_calls


class NativeSystemTest(unittest.TestCase):
    def instruction(self, raw):
        return f'    ppc_fallback_instruction(ctx, 0x{raw:08X}u, 0xFFF00108u);\n    return;'

    def test_real_hid0_instruction_has_a_static_native_call(self):
        result, counts = resolve_system_calls(self.instruction(0x7C90FBA6))
        self.assertIn('ppc_mtspr(ctx, 1008u, ctx->gpr[4], 0xFFF00108u)', result)
        self.assertIn('if (ctx->exception) return;', result)
        self.assertIn('ctx->pc = 0xFFF0010Cu;', result)
        self.assertEqual(counts, {'mtspr': 1})
        self.assertNotIn('fallback', result)

    def test_spr_encoding_across_both_halves(self):
        for spr in (22, 287, 528, 542, 1008, 1023):
            for xo, name in ((339, 'mfspr'), (467, 'mtspr')):
                raw = (31 << 26) | (7 << 21) | ((spr & 31) << 16) | ((spr >> 5) << 11) | (xo << 1)
                result, counts = resolve_system_calls(self.instruction(raw))
                self.assertIn(f'ppc_{name}(ctx, {spr}u,', result)
                self.assertEqual(counts, {name: 1})

    def test_unknown_instruction_stays_loud(self):
        source = self.instruction(0xFFFFFFFF)
        self.assertEqual(resolve_system_calls(source), (source, {}))

    def test_cache_operation_and_zero_base(self):
        for xo, name in ((54, 'DCBST'), (86, 'DCBF'), (470, 'DCBI'), (982, 'ICBI')):
            raw = (31 << 26) | (9 << 11) | (xo << 1)
            result, _ = resolve_system_calls(self.instruction(raw))
            self.assertIn(f'PPC_CACHE_{name}, ctx->gpr[9],', result)


if __name__ == '__main__': unittest.main()
