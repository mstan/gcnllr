# SPDX-License-Identifier: MIT
"""title.py replay staging/arguments and Gameplay Diagnostics retention, with mocks."""
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import title
import title_runtime
import disc_import


PROFILE = {"name": "Test Title", "application": {"receipt": "receipt.json", "widescreen": True},
           "display_pixel_aspect_address": "0x80001234", "input": {"kind": "disc"}}


class ReplayCommandTests(unittest.TestCase):
    def test_command_plays_the_recording_without_cards_sram_or_debug_port(self):
        command = title_runtime.replay_command(
            Path("E:/w/gcnllr-native-reset.exe"), Path("F:/bios/ipl.bin"), Path("E:/iso/game.iso"),
            Path("E:/r/profile"), Path("E:/r/profile/display-cache"), Path("E:/p/sessions/play-1"),
            "E:/w/module.dll", until_field=900, paced_from_field=800, verify_full=True,
            hidden=True, mute=True, unpaced=True, inputs_only=True)
        self.assertEqual(command, [
            str(Path("E:/w/gcnllr-native-reset.exe")), str(Path("F:/bios/ipl.bin")), "--play",
            "--disc", str(Path("E:/iso/game.iso")),
            "--graphics", str(Path("E:/r/profile")), str(Path("E:/r/profile/display-cache")),
            "--module", "E:/w/module.dll",
            "--session-replay", str(Path("E:/p/sessions/play-1/replay")),
            "--replay-until-field", "900", "--replay-paced-from-field", "800", "--replay-verify-full",
            "--replay-inputs-only", "--hidden", "--mute", "--unpaced"])
        for forbidden in ("--card-a", "--card-b", "--sram", "--debug-port", "--session-record"):
            self.assertNotIn(forbidden, command)

    def test_minimal_command(self):
        command = title_runtime.replay_command(Path("x.exe"), Path("ipl.bin"), Path("d.iso"), Path("p"),
                                               Path("p/c"), Path("s"), None)
        self.assertEqual(command[-2:], ["--session-replay", str(Path("s/replay"))])
        self.assertNotIn("--module", command)
        self.assertNotIn("--replay-inputs-only", command)


class TitleEntryTests(unittest.TestCase):
    def test_replay_subcommand_forwards_every_option_and_exit_code(self):
        with tempfile.TemporaryDirectory() as root:
            title_json = Path(root) / "title.json"
            title_json.write_text(json.dumps(PROFILE), encoding="utf-8")
            with patch.object(title_runtime, "replay", return_value=2) as replay:
                code = title.main(["--title", str(title_json), "replay", "--session", "S", "--work-root", "W",
                                   "--profile", "P", "--until-field", "10", "--paced-from-field", "5",
                                   "--verify-full", "--hidden", "--mute", "--unpaced", "--empty-render-cache",
                                   "--inputs-only"])
        self.assertEqual(code, 2)
        args, kwargs = replay.call_args
        self.assertEqual(args[0], Path("W").resolve())
        self.assertIsNone(args[1])
        self.assertIsNone(args[2])
        self.assertEqual(args[3:], (Path("P"), Path("S")))
        self.assertEqual(kwargs, {"until_field": 10, "paced_from_field": 5, "verify_full": True, "hidden": True,
                                  "mute": True, "unpaced": True, "empty_render_cache": True,
                                  "inputs_only": True})

    def test_play_records_by_default_and_can_start_without_the_recipe_seed(self):
        with tempfile.TemporaryDirectory() as root:
            title_json = Path(root) / "title.json"
            title_json.write_text(json.dumps(PROFILE), encoding="utf-8")
            base = ["--title", str(title_json), "play", "--work-root", "W", "--bios", "B", "--profile", "P"]
            with patch.object(title_runtime, "play", return_value=0) as play:
                title.main(base)
                self.assertTrue(play.call_args.kwargs["diagnostics"])
                self.assertTrue(play.call_args.kwargs["recipe_seed"])
                title.main(base + ["--no-recipe-seed", "--no-diagnostics"])
                self.assertFalse(play.call_args.kwargs["diagnostics"])
                self.assertFalse(play.call_args.kwargs["recipe_seed"])

    def test_replay_start_errors_are_reported(self):
        with tempfile.TemporaryDirectory() as root:
            title_json = Path(root) / "title.json"
            title_json.write_text(json.dumps(PROFILE), encoding="utf-8")
            with patch.object(title_runtime, "replay", side_effect=ValueError("no recording")):
                # Distinct from a runtime failure (1) and every replay verdict.
                self.assertEqual(title.main(["--title", str(title_json), "replay", "--session", "S",
                                             "--work-root", "W", "--profile", "P"]),
                                 title_runtime.REPLAY_NOT_STARTED)
        self.assertEqual(title_runtime.REPLAY_NOT_STARTED, 5)


class ReplayStagingTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)
        self.owner = self.root / "owner-profile"
        self.recording = self.owner / "sessions" / "play-abc"
        (self.recording / "replay").mkdir(parents=True)
        (self.recording / "replay" / "session.replay").write_text("GCNREPLAY 3\n", encoding="utf-8")
        self.recorded_env = {"GCNLLR_EFB_SCALE": "2", "GCNLLR_DISPLAY_FILL_WINDOW": "1",
                             "GCNLLR_DISPLAY_PIXEL_ASPECT": "0x80001234", "GCNLLR_FRAME_INTERPOLATION": "60",
                             "GCN_WINDOW_TITLE": "Test Title"}
        (self.recording / "session.json").write_text(json.dumps({
            "command": ["exe", str(self.root / "ipl.bin"), "--play", "--disc", str(self.root / "game.iso"),
                        "--card-a", str(self.owner / "MemoryCardA.raw"), "--sram", str(self.owner / "SRAM.raw"),
                        "--session-record", str(self.recording / "replay")],
            "replay_environment": self.recorded_env, "netplay": False}), encoding="utf-8")
        for name in ("ipl.bin", "game.iso"):
            (self.root / name).write_bytes(b"x")
        self.executable = self.root / "work" / "gcnllr-native-reset.exe"
        self.executable.parent.mkdir()
        host = self.root / "work" / "host.json"
        host.write_text(json.dumps({"firmware": {"identity": {"ipl": "ipl-sha"}},
                                    "configuration": {"graphics": "aurora"}}), encoding="utf-8")
        self.receipt = {"runtime": "recompcore", "native_host": str(host), "native_module": None}
        self.closure = {"executable": {"path": str(self.executable), "sha256": "exe"}, "runtime_libraries": {}}

    def run_replay(self, profile, result=("diverged", 2), **options):
        calls = {}

        def fake_run(command, cwd, env, stdout, stderr, creationflags):
            calls.update(command=command, cwd=Path(cwd), env=env)
            outcome, status = result
            if outcome is not None:
                (Path(cwd) / "replay-result.json").write_text(json.dumps({"outcome": outcome,
                                                                          "fields_verified": 7}), encoding="utf-8")
            return subprocess.CompletedProcess(command, status)

        with (patch.object(title_runtime, "PROFILE", PROFILE), patch.object(title_runtime, "ROOT", self.root),
              patch.object(title_runtime, "load_receipt", return_value=self.receipt),
              patch.object(title_runtime.workflow, "artifact_closure", return_value=dict(self.closure)),
              patch.object(title_runtime.workflow, "identity", return_value={"sha256": "ipl-sha"}),
              patch.object(title_runtime.workflow, "validate_original_identity", return_value={"sha256": "disc"}),
              # The packaged recomp-image-core reader reports a full-size plain image.
              patch.object(disc_import, "describe", return_value={"container": "gcm", "size": 1}),
              patch.object(title_runtime, "pipeline_cache_seed", return_value=Path("seed.db")) as seed,
              patch.object(title_runtime.subprocess, "run", side_effect=fake_run),
              patch.dict(os.environ, {"GCNLLR_CONTROLLER_PROFILE": str(self.owner / "controllers.cfg"),
                                      "GCNLLR_EFB_SCALE": "4", "GCNLLR_TEST_INPUT_SCRIPT": "script.txt"})):
            code = title_runtime.replay(self.root / "work", None, None, profile, self.recording, **options)
        return code, calls, seed

    def test_stages_like_play_in_a_new_profile_and_returns_the_exit_code(self):
        profile = self.root / "replays"
        code, calls, seed = self.run_replay(profile, until_field=50, hidden=True, mute=True, unpaced=True)
        self.assertEqual(code, 2)
        out = calls["cwd"]
        self.assertEqual(out.parent, (profile / "sessions").resolve())
        self.assertTrue(out.name.startswith("replay-"))
        self.assertTrue((out / "run.log").is_file())
        command = calls["command"]
        self.assertEqual(command[:3], [str(self.executable), str(self.root / "ipl.bin"), "--play"])
        self.assertIn("--session-replay", command)
        self.assertEqual(command[command.index("--session-replay") + 1], str(self.recording / "replay"))
        self.assertEqual(command[command.index("--graphics") + 1:command.index("--graphics") + 3],
                         [str(profile.resolve()), str(profile.resolve() / "display-cache")])
        for flag in ("--hidden", "--mute", "--unpaced"):
            self.assertIn(flag, command)
        self.assertEqual(command[command.index("--replay-until-field") + 1], "50")
        self.assertNotIn(str(self.owner / "MemoryCardA.raw"), command)
        env = calls["env"]
        for name, value in self.recorded_env.items():
            self.assertEqual(env[name], value)  # the recording's settings, not this shell's
        self.assertNotIn("GCNLLR_CONTROLLER_PROFILE", env)
        self.assertNotIn("GCNLLR_TEST_INPUT_SCRIPT", env)
        self.assertEqual(env["GCNLLR_SESSION_DIRECTORY"], str(out))
        self.assertEqual(env["GCNLLR_PIPELINE_CACHE_SEED"], "seed.db")
        self.assertEqual(env["SDL_AUDIODRIVER"], "dummy")
        self.assertEqual(seed.call_args.args[1], profile.resolve() / "display-cache")
        meta = json.loads((out / "session.json").read_text(encoding="utf-8"))
        self.assertEqual(meta["replay_of"], str(self.recording))
        self.assertFalse(any((self.owner / name).exists() for name in ("display-cache", "game.lock")))

    def test_runtime_status_without_a_replay_result_is_a_host_failure(self):
        # A runtime that exits 2 before opening the recording (a usage or
        # module error) must not read as "refused or diverged".
        for status in (0, 2):
            code, _, _ = self.run_replay(self.root / f"replays-noresult-{status}", result=(None, status))
            self.assertEqual(code, title_runtime.REPLAY_HOST_FAILURE)
        code, _, _ = self.run_replay(self.root / "replays-incomplete", result=("incomplete", 4))
        self.assertEqual(code, title_runtime.REPLAY_INCOMPLETE)

    def test_replay_prunes_its_own_profile(self):
        with patch.object(title_runtime, "retain_replays") as retain:
            code, calls, _ = self.run_replay(self.root / "replays-retained")
        self.assertEqual(code, 2)
        self.assertEqual(retain.call_args.args[0], (self.root / "replays-retained").resolve())
        self.assertEqual(retain.call_args.kwargs["keep"], calls["cwd"].name)

    def test_empty_render_cache_passes_no_seed(self):
        code, calls, seed = self.run_replay(self.root / "replays-empty", empty_render_cache=True)
        self.assertEqual(code, 2)
        seed.assert_not_called()
        self.assertNotIn("GCNLLR_PIPELINE_CACHE_SEED", calls["env"])

    def test_refuses_the_recording_players_profile_and_netplay(self):
        for profile in (self.owner, self.owner / "replays"):
            with self.assertRaisesRegex(ValueError, "new replay profile"):
                self.run_replay(profile)
        meta = json.loads((self.recording / "session.json").read_text(encoding="utf-8"))
        meta["netplay"] = True
        (self.recording / "session.json").write_text(json.dumps(meta), encoding="utf-8")
        with self.assertRaisesRegex(ValueError, "Netplay"):
            self.run_replay(self.root / "replays")

    def test_legacy_sessions_reconstruct_the_view_settings(self):
        with patch.object(title_runtime, "PROFILE", PROFILE):
            env = title_runtime.recorded_environment({"widescreen_aspect": "16:9", "interpolation_fps": 0})
        self.assertEqual(env, {"GCNLLR_FRAME_INTERPOLATION": "0", "GCNLLR_DISPLAY_FILL_WINDOW": "1",
                               "GCNLLR_DISPLAY_PIXEL_ASPECT": "0x80001234", "GCNLLR_DISPLAY_ASPECT": "16:9"})


class RetentionTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.profile = Path(self.temporary.name)

    def session(self, name, size, age):
        root = self.profile / "sessions" / name
        replay = root / "replay"
        replay.mkdir(parents=True)
        (replay / "session.replay").write_bytes(b"r" * size)
        (replay / "session.replay.state").write_bytes(b"s" * 10)
        (replay / "notes.txt").write_text("not the recorder's", encoding="utf-8")
        (root / "run.log").write_text("log", encoding="utf-8")
        stamp = 1_700_000_000 + age
        for path in replay.iterdir():
            os.utime(path, (stamp, stamp))
        return root

    def test_keeps_newest_sessions_and_byte_limit_deleting_only_recorder_files(self):
        sessions = [self.session(f"play-{i}", 100, i) for i in range(6)]  # play-5 is the newest
        current = self.session("play-current", 1, 100)
        other = self.session("replay-x", 100, 50)  # replay sessions are their own pool
        removed = title_runtime.retain_replays(self.profile, keep="play-current", sessions=3, limit=10_000)
        self.assertEqual(sorted(path.parent.name for path in removed), ["play-0", "play-1", "play-2"])
        for root in sessions[:3]:
            self.assertFalse((root / "replay" / "session.replay").exists())
            self.assertFalse((root / "replay" / "session.replay.state").exists())
            self.assertTrue((root / "replay" / "notes.txt").exists())  # not the recorder's file
            self.assertTrue((root / "run.log").exists())
        for root in (*sessions[3:], current, other):
            self.assertTrue((root / "replay" / "session.replay").exists())
        # The byte limit applies first when it is tighter: 110 bytes per session.
        removed = title_runtime.retain_replays(self.profile, keep="play-current", sessions=20, limit=230)
        self.assertEqual([path.parent.name for path in removed], ["play-3"])
        self.assertTrue((sessions[5] / "replay" / "session.replay").exists())

    def replay_session(self, name, cache_bytes, age, *, full_log=0):
        root = self.profile / "sessions" / name
        cache = root / "render-cache" / "pipelines"
        cache.mkdir(parents=True)
        (cache / "cache.db").write_bytes(b"c" * cache_bytes)
        (root / "render-cache-2").mkdir()
        (root / "render-cache-2" / "seed.db").write_bytes(b"s" * 10)
        if full_log:
            (root / "replay-full.log").write_bytes(b"f" * full_log)
        for report in ("replay-result.json", "run.log", "hitches.json"):
            (root / report).write_text("{}", encoding="utf-8")
        stamp = 1_700_000_000 + age
        for path in (cache / "cache.db", root / "render-cache-2" / "seed.db", root / "replay-full.log"):
            if path.exists():
                os.utime(path, (stamp, stamp))
        return root

    def test_replay_sessions_are_bounded_by_count_and_size_keeping_reports(self):
        replays = [self.replay_session(f"replay-{i}", 100, i, full_log=20 if i == 0 else 0) for i in range(5)]
        current = self.replay_session("replay-current", 100, 0)  # the replay running now is never pruned
        plays = [self.session(f"play-{i}", 100, i) for i in range(2)]
        removed = title_runtime.retain_replays(self.profile, keep="replay-current", sessions=2, limit=10_000)
        self.assertEqual(sorted(path.name for path in removed), ["replay-0", "replay-1", "replay-2"])
        for root in replays[:3]:
            self.assertFalse((root / "render-cache").exists())
            self.assertFalse((root / "render-cache-2").exists())
            self.assertFalse((root / "replay-full.log").exists())
            for report in ("replay-result.json", "run.log", "hitches.json"):
                self.assertTrue((root / report).exists())  # evidence stays
        for root in (*replays[3:], current):
            self.assertTrue((root / "render-cache" / "pipelines" / "cache.db").exists())
        for root in plays:  # a separate pool: replays never evict Play recordings
            self.assertTrue((root / "replay" / "session.replay").exists())
        # Byte limit: 110 bytes of cache per replay session.
        removed = title_runtime.retain_replays(self.profile, keep="replay-current", sessions=20, limit=150)
        self.assertEqual([path.name for path in removed if path.name.startswith("replay-")], ["replay-3"])
        self.assertTrue((replays[4] / "render-cache").exists())

    def test_replay_cache_links_are_not_followed(self):
        outside = self.profile / "outside"
        outside.mkdir()
        (outside / "keep.db").write_bytes(b"k")
        root = self.profile / "sessions" / "replay-linked"
        root.mkdir(parents=True)
        try:
            os.symlink(outside, root / "render-cache", target_is_directory=True)
        except (OSError, NotImplementedError):
            try:  # Windows without the symlink privilege: a junction
                import _winapi
                _winapi.CreateJunction(str(outside), str(root / "render-cache"))
            except (ImportError, OSError, AttributeError):
                self.skipTest("directory links are unavailable")
        self.replay_session("replay-new", 10, 10)
        title_runtime.retain_replays(self.profile, sessions=1)
        self.assertTrue((outside / "keep.db").exists())

    def test_empty_recorder_directory_is_removed(self):
        root = self.profile / "sessions" / "play-old"
        (root / "replay").mkdir(parents=True)
        (root / "replay" / "session.replay").write_bytes(b"x")
        os.utime(root / "replay" / "session.replay", (1_600_000_000, 1_600_000_000))
        self.session("play-new", 10, 10)
        title_runtime.retain_replays(self.profile, sessions=1)
        self.assertFalse((root / "replay").exists())
        self.assertTrue(root.exists())

    def test_defaults_are_documented_values(self):
        self.assertEqual((title_runtime.RETAIN_SESSIONS, title_runtime.RETAIN_BYTES), (20, 2 * 1024 ** 3))


if __name__ == "__main__":
    unittest.main()
