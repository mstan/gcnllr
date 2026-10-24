# SPDX-License-Identifier: MIT
import argparse
import json
from pathlib import Path
import sys
import tempfile
import unittest
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
from cpu_coverage import add_cpu_options, receipt_path, summarize_journal
from reference_build import ReferenceBuild


class CpuDevelopmentLoop(unittest.TestCase):
    def test_modes_retain_distinct_artifacts(self):
        parser = argparse.ArgumentParser()
        add_cpu_options(parser)
        self.assertTrue(parser.parse_args([]).coverage)
        self.assertTrue(parser.parse_args(["--coverage"]).coverage)
        self.assertFalse(parser.parse_args(["--strict"]).coverage)
        work = Path("unused")
        self.assertNotEqual(receipt_path(work, "reference", True), receipt_path(work, "reference", False))
        # Avoid creating any work directories: runner naming is pure.
        dev, strict = object.__new__(ReferenceBuild), object.__new__(ReferenceBuild)
        for build, required in ((dev, False), (strict, True)):
            build.native_required, build.native_gx, build.aurora = required, True, None
            build.build, build.suffix = work, ".exe"
            build.variant = "-optimized"
        self.assertEqual(dev.runner.name, "gcnllr-native-optimized.exe")
        self.assertEqual(strict.runner.name, "gcnllr-native-optimized-strict.exe")

    def test_missing_truncated_or_inconsistent_evidence_cannot_pass(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "misses.jsonl"
            self.assertIsNone(summarize_journal(path)["zero_fallback"])
            for text in ('{"event":', '{"event":"summary"}\n',
                         '{"event":"summary","instructions":0,"unique_misses":1}\n'):
                path.write_text(text)
                self.assertFalse(summarize_journal(path)["journal_complete"])
                self.assertIsNone(summarize_journal(path)["zero_fallback"])
            path.write_text(json.dumps({"event": "summary", "instructions": 0, "unique_misses": 0})+"\n")
            self.assertTrue(summarize_journal(path)["zero_fallback"])
            with path.open("a") as stream:
                stream.write('{"event":"capture_begin"}\n')
            self.assertIsNone(summarize_journal(path)["zero_fallback"])


if __name__ == "__main__":
    unittest.main()
