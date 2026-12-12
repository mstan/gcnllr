# SPDX-License-Identifier: MIT
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import hitch_report

MS = 1_000_000


def sample(field, time_ms, *, scanout_ms=None, address=0x100, draws=1, copies=0, disc_io_ms=0, host_ms=0):
    return {"field": field, "time_ns": time_ms * MS, "draws": draws, "display_copies": copies,
            "texture_copies": 0, "disc_io_ns": disc_io_ms * MS, "host_ns": host_ms * MS,
            "timeline": {"scanout_time_ns": (scanout_ms if scanout_ms is not None else time_ms + 1) * MS,
                         "scanout_xfb_address": address}}


def event(cause, time_ms, duration_ms, detail=0, **extra):
    return {"sequence": 0, "field": 0, "present": 0, "time_ns": time_ms * MS, "duration_ns": duration_ms * MS,
            "cause": cause, "key": "0" * 16, "detail": detail, **extra}


class HitchReport(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.session = Path(self.directory.name)

    def tearDown(self):
        self.directory.cleanup()

    def write(self, *, events=(), counters=(), first_available=1, samples=None, frames=None, costs_first=1):
        (self.session / "hitches.json").write_text(json.dumps(
            {"version": 1, "written": len(events) + first_available - 1, "first_available": first_available,
             "events": list(events), "counters": list(counters)}))
        if samples is not None:
            (self.session / "frame-costs.json").write_text(json.dumps(
                {"version": 1, "first_available": costs_first, "samples": samples}))
        if frames is not None:
            rows = "".join(f"{index},{time_ms * MS},0,0,0,0\n" for index, time_ms in frames)
            (self.session / "frame-times.csv").write_text(
                "frame,time_ns,present_call_ns,copy_readback_ns,main_cpu_cycles,completion_service_ns\n" + rows)

    def test_field_costs_stand_in_for_absent_frame_times(self):
        self.write(events=[event("specialized_pipeline_wait", 120, 95, 11, reason="lighting_without_normal")],
                   counters=[{"cause": "async_queued", "detail": 0, "reason": "ready", "count": 3},
                             {"cause": "fallback_refusal", "detail": 11, "reason": "lighting_without_normal",
                              "count": 2}],
                   samples=[sample(1, 10, address=0, draws=0), sample(2, 27, address=0, draws=0),
                            sample(3, 100, copies=1), sample(4, 117),
                            sample(5, 218, copies=1, disc_io_ms=3, host_ms=90), sample(6, 235)])
        result = hitch_report.report(self.session)
        self.assertEqual(result["interval_source"], "frame-costs.json")
        self.assertEqual(result["first_scanout_ns"], 101 * MS)  # hidden firmware fields present nothing
        self.assertEqual((result["attributed"], result["unattributed"], result["outside_loading"]), (1, 0, 1))
        finding = result["intervals"][0]
        self.assertEqual((finding["present"], finding["index_kind"], finding["fields"]), (5, "field", [5]))
        self.assertEqual(finding["causes"], ["specialized_pipeline_wait"])
        self.assertEqual((finding["disc_io_ms"], finding["phase_ms"]["host_ns"]), (3, 90))
        self.assertEqual(result["counters"], [
            {"cause": "async_queued", "detail": 0, "count": 3},
            {"cause": "fallback_refusal", "detail": 11, "reason": "lighting_without_normal", "count": 2}])

    def test_boot_loading_pacing_and_unattributed_intervals(self):
        self.write(events=[event("audio_throttle", 618, 80), event("compile", 720, 50),
                           event("dropped_frame", 730, 17)],
                   frames=[(1, 0), (2, 500), (3, 517), (4, 600), (5, 617), (6, 700), (7, 717), (8, 800)],
                   samples=[sample(10, 499), sample(11, 516), sample(12, 599, draws=0),
                            sample(13, 616), sample(14, 699), sample(15, 716), sample(16, 799)])
        result = hitch_report.report(self.session)
        self.assertEqual(result["interval_source"], "frame-times.csv")
        statuses = [(finding["present"], finding["status"]) for finding in result["intervals"]]
        self.assertEqual(statuses, [(2, "boot"), (4, "loading"), (6, "pacing"), (8, "unattributed")])
        self.assertEqual(result["intervals"][1]["loading_basis"], "no_draws_or_copies")
        self.assertEqual(result["intervals"][2]["attributed_ms"], 0)
        self.assertEqual(result["intervals"][2]["pacing_ms"], 80)
        # Background compile and dropped frames are context, not attribution.
        self.assertEqual(result["intervals"][3]["dropped_frames"], 1)
        self.assertEqual(result["intervals"][3]["causes"], [])
        self.assertEqual((result["boot"], result["loading"], result["outside_loading"], result["dropped_frames"]),
                         (1, 1, 2, 1))

    def test_wrapped_ring_reports_evicted_intervals_with_retained_window(self):
        self.write(events=[event("disc_io", 1000, 1), event("disc_io", 3000, 1)], first_available=5,
                   frames=[(1, 0), (2, 17), (3, 100), (4, 1000), (5, 1083)])
        result = hitch_report.report(self.session)
        self.assertEqual([finding["status"] for finding in result["intervals"]],
                         ["evicted", "evicted", "unattributed"])
        self.assertTrue(result["retained"]["hitch_events"]["wrapped"])
        self.assertEqual(result["retained"]["hitch_events"]["seconds"], 2.0)
        self.assertIn("evicted (no data retained)", result["intervals"][0]["note"])
        self.assertIn("2.000 s", result["intervals"][0]["note"])
        self.assertEqual(result["evicted"], 2)

    def test_cost_ring_that_lost_fields_does_not_invent_boot(self):
        self.write(frames=[(1, 0), (2, 100), (3, 117)],
                   samples=[sample(9000, 99), sample(9001, 116)], costs_first=5000)
        result = hitch_report.report(self.session)
        self.assertEqual([finding["status"] for finding in result["intervals"]], ["unattributed"])
        self.assertFalse(result["intervals"][0]["frame_costs_retained"])

    def test_cli_explicit_loading_and_missing_inputs(self):
        self.write(frames=[(1, 0), (2, 17), (3, 100), (4, 117)])
        output = self.session / "report" / "hitches-report.json"
        with patch("builtins.print"):
            self.assertEqual(hitch_report.main([str(self.session), "--output", str(output), "--loading", "3:3"]), 0)
        result = json.loads(output.read_text(encoding="utf-8"))
        self.assertEqual(result["intervals"][0]["loading_basis"], "explicit")
        (self.session / "frame-times.csv").unlink()
        with patch("sys.stderr"), self.assertRaises(SystemExit) as failed:
            hitch_report.main([str(self.session), "--output", str(output)])
        self.assertEqual(failed.exception.code, 2)


if __name__ == "__main__":
    unittest.main()
