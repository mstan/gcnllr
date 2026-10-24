# SPDX-License-Identifier: MIT
import json
from pathlib import Path
import sys
import tempfile
import unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
from dsp_coverage import summarize_journal


class DspCoverage(unittest.TestCase):
    def report(self,events):
        with tempfile.TemporaryDirectory() as root:
            path=Path(root)/"dsp.jsonl"
            path.write_text("".join(json.dumps(e)+"\n" for e in events))
            return summarize_journal(path)

    def events(self,native=99,interpreted=0,misses=0,failed=False):
        return [{"event":"capture_begin","backend":"aot","strict":True},
                {"event":"code_binding","base":32768,"hash":"1234567890abcdef","compiled":True},
                {"event":"summary","native_instructions":native,"interpreter_instructions":interpreted,
                 "unique_misses":misses,"bindings":1,"failed":failed}]

    def test_native_execution_required(self):
        self.assertTrue(self.report(self.events())["zero_fallback"])
        self.assertFalse(self.report(self.events(native=0))["zero_fallback"])

    def test_incomplete_or_inconsistent_cannot_pass(self):
        events=self.events()
        for invalid in ([],events[1:],events[:-1],events+events[-1:],events+[{}],self.events(misses=1)):
            self.assertIsNone(self.report(invalid)["zero_fallback"])

    def test_failed_and_interpreted_are_reported(self):
        for events in (self.events(failed=True),self.events(interpreted=1)):
            self.assertFalse(self.report(events)["zero_fallback"])


if __name__=="__main__":unittest.main()
