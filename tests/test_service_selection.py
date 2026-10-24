# SPDX-License-Identifier: MIT
import argparse
import itertools
from pathlib import Path
import sys
import unittest
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from cpu_coverage import receipt_path
from service_selection import GROUPS, add_service_options, resolve_dsp, selection, variant_suffix


class ServiceComposition(unittest.TestCase):
    def test_profile_dsp_defaults_and_explicit_floor(self):
        parser=argparse.ArgumentParser();add_service_options(parser,default_dsp=None)
        self.assertEqual(resolve_dsp("machine-native",parser.parse_args([]).dsp),"aot")
        for profile in ("reference","bios-aurora","windwaker-comparison"):
            self.assertEqual(resolve_dsp(profile,parser.parse_args([]).dsp),"lle")
        for profile in ("reference","machine-native"):
            for provider in ("lle","aot"):
                self.assertEqual(resolve_dsp(profile,parser.parse_args(["--dsp",provider]).dsp),provider)

    def test_default_and_mixed_groups(self):
        parser = argparse.ArgumentParser()
        add_service_options(parser)
        self.assertEqual(selection(True, parser.parse_args([]).lle), dict.fromkeys(GROUPS, "HLE"))
        mixed = parser.parse_args(["--lle", "firmware", "--lle", "clock"])
        self.assertEqual(selection(True, mixed.lle), {"graphics": "HLE", "firmware": "LLE", "clock": "LLE"})
        self.assertEqual(selection(False), dict.fromkeys(GROUPS, "LLE"))
        with self.assertRaises(ValueError): selection(False, ["graphics"])
        with self.assertRaises(ValueError): selection(True, ["unknown"])

    def test_all_compositions_have_distinct_stable_receipts(self):
        names = set()
        for flags in itertools.product((False, True), repeat=len(GROUPS)):
            lle = [g for g, enabled in zip(GROUPS, flags) if enabled]
            suffix = variant_suffix(lle)
            self.assertEqual(suffix, variant_suffix(list(reversed(lle))+lle))
            for coverage in (True, False):
                for dsp_suffix in ("","-dsp-aot"):
                    names.add(receipt_path(Path("work"), "machine-native", coverage, suffix+dsp_suffix))
        self.assertEqual(len(names), 32)
