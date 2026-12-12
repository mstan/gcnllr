# SPDX-License-Identifier: MIT
import io
import json
from pathlib import Path
import sqlite3
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch
from contextlib import closing

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import pipeline_cache
import release_policy
import title_package
import title_runtime
import recompcore_build


def config(version, marker, size=32):
    return struct.pack("<I", version) + bytes([marker]) * (size - 4)


def abi():
    return {"format": pipeline_cache.ABI_FORMAT, "version": 1, "schema": 1, "endianness": "little",
            "types": [{"type": kind, "config_version": version, "config_size": size}
                      for kind, version, size in ((0, 2, 32), (1, 20, 32), (2, 0, 0), (3, 13, 32))]}


def make(path, rows, schema=1, wal=True):
    with closing(sqlite3.connect(path, isolation_level=None)) as db:
        if wal:
            db.execute("PRAGMA journal_mode=WAL")
        for statement in pipeline_cache.DDL:
            db.execute(statement)
        db.execute("INSERT INTO aurora_schema VALUES (?)", (schema,))
        db.executemany("INSERT INTO pipeline_cache VALUES (?,?,?,?,?,?)",
                       [(kind, key, version, len(blob), blob, first) for kind, key, version, blob, first in rows])
    return path


class PipelineCache(unittest.TestCase):
    def setUp(self):
        self.directory = tempfile.TemporaryDirectory()
        self.root = Path(self.directory.name)
        self.profile = {"disc_id": "GALE01", "revision": 2, "disc_sha256": "a" * 64,
                        "application": {"pipeline_manifest": "shaders/pipelines.json"}}
        self.abi = abi()

    def manifest(self, name="pipelines.json", rows=None):
        source = make(self.root / (name + ".db"), rows or [(1, -2, 20, config(20, 1), 7)])
        output = self.root / name
        pipeline_cache.export_manifest(output, [source], self.profile, runtime_abi=self.abi)
        return output

    def tearDown(self):
        self.directory.cleanup()

    def test_selected_contract_comes_from_the_renderer(self):
        core = self.root / "core"
        selector = core / "native/gx/recipe_abi.py"
        selector.parent.mkdir(parents=True)
        selector.write_text("# Renderer fixture; invocation is mocked.\n", encoding="utf-8")
        selected = {**self.abi, "variant": "retail",
                    "source_sha256": {"native/gx/recipe_abi.json": "a" * 64}}
        with patch("pipeline_cache.subprocess.check_output", return_value=json.dumps(selected)) as run:
            actual = pipeline_cache.selected_runtime_recipe_abi("retail", False, core_source=core)
        self.assertEqual(actual, selected)
        self.assertEqual(run.call_args.args[0], [sys.executable, "-B", str(selector),
                         "--render-pipeline", "retail", "--gpu-frame-packets", "OFF"])
        with self.assertRaisesRegex(pipeline_cache.CacheError, "boolean"):
            pipeline_cache.selected_runtime_recipe_abi("retail", "OFF", core_source=core)
        with patch("pipeline_cache.subprocess.check_output", return_value=json.dumps(self.abi)):
            with self.assertRaisesRegex(pipeline_cache.CacheError, "source identity"):
                pipeline_cache.selected_runtime_recipe_abi("retail", False, core_source=core)

    def test_configured_contract_rejects_stale_selection_and_sources(self):
        selected = {**self.abi, "variant": "retail",
                    "source_sha256": {"native/gx/recipe_abi.json": "a" * 64}}
        artifact = self.root / "configured.json"
        artifact.write_text(json.dumps(selected), encoding="utf-8")
        self.assertEqual(pipeline_cache.configured_recipe_abi(artifact, selected), self.abi)
        for changed in ({**selected, "variant": "packet"},
                        {**selected, "source_sha256": {"native/gx/recipe_abi.json": "b" * 64}}):
            with self.subTest(changed=changed), self.assertRaisesRegex(pipeline_cache.CacheError, "differ"):
                pipeline_cache.configured_recipe_abi(artifact, changed)
        with self.assertRaisesRegex(pipeline_cache.CacheError, "cannot read configured"):
            pipeline_cache.configured_recipe_abi(self.root / "absent.json", selected)

    def test_host_and_preflight_resolve_the_same_renderer_defaults(self):
        with patch("pipeline_cache.selected_runtime_recipe_abi", return_value=self.abi) as select:
            self.assertEqual(recompcore_build.renderer_recipe_contract(), self.abi)
            select.assert_called_with("retail", False, core_source=None)
            recompcore_build.renderer_recipe_contract(game_state=True)
            select.assert_called_with("packet", False, core_source=None)
            recompcore_build.renderer_recipe_contract(render_pipeline="retail", gpu_frame_packets=True)
            select.assert_called_with("retail", True, core_source=None)
            select.reset_mock()
            self.assertIsNone(recompcore_build.renderer_recipe_contract(graphics="software"))
            select.assert_not_called()

    def test_union_keeps_earliest_frame_in_load_order(self):
        a = make(self.root / "a.db", [(1, 7, 20, config(20, 1), 50), (1, 3, 20, config(20, 2), 9),
                                      (0, 5, 2, config(2, 3), 1)])
        b = make(self.root / "b.db", [(1, 7, 20, config(20, 1), 4), (1, -2, 20, config(20, 4), 9)])
        out = self.root / "bundle" / "initial_pipeline_cache.db"
        report = pipeline_cache.merge(out, [a, b])
        self.assertEqual(report["rows"], 4)
        self.assertEqual(report["pipelines"], {"clear:v2": 1, "gx:v20": 3})
        with closing(sqlite3.connect(out)) as db:
            rows = db.execute("SELECT type, hash, first_frame_used FROM pipeline_cache ORDER BY rowid").fetchall()
            self.assertEqual(rows, [(0, 5, 1), (1, 7, 4), (1, -2, 9), (1, 3, 9)])
            self.assertEqual(db.execute("PRAGMA journal_mode").fetchone()[0], "delete")
        # Read-only opens (the runtime's seed path) need a rollback-journal header.
        self.assertEqual(out.read_bytes()[18:20], b"\x01\x01")

    def test_output_is_deterministic_and_can_grow_in_place(self):
        a = make(self.root / "a.db", [(1, 1, 20, config(20, 1), 3)])
        b = make(self.root / "b.db", [(1, 2, 20, config(20, 2), 1)])
        first, second = self.root / "first.db", self.root / "second.db"
        pipeline_cache.merge(first, [a, b])
        pipeline_cache.merge(second, [b, a])
        self.assertEqual(first.read_bytes(), second.read_bytes())
        c = make(self.root / "c.db", [(1, 3, 20, config(20, 3), 2), (1, 1, 20, config(20, 1), 9)])
        report = pipeline_cache.merge(first, [first, c])
        self.assertEqual((report["rows"], report["added"]), (3, 1))

    def test_refuses_other_schema_and_malformed_rows(self):
        cases = {
            "schema": make(self.root / "s.db", [(1, 1, 20, config(20, 1), 1)], schema=2),
            "header": make(self.root / "h.db", [(1, 1, 20, config(19, 1), 1)]),
            "type": make(self.root / "t.db", [(9, 1, 20, config(20, 1), 1)]),
            "frame": make(self.root / "f.db", [(1, 1, 20, config(20, 1), -1)]),
            "sizes": make(self.root / "z.db", [(1, 1, 20, config(20, 1), 1), (1, 2, 20, config(20, 1, 40), 1)]),
        }
        (self.root / "junk.db").write_bytes(b"not a database" * 100)
        cases["junk"] = self.root / "junk.db"
        cases["missing"] = self.root / "missing.db"
        for name, path in cases.items():
            with self.subTest(name), self.assertRaises(pipeline_cache.CacheError):
                pipeline_cache.merge(self.root / f"out-{name}.db", [path])
            self.assertFalse((self.root / f"out-{name}.db").exists())

    def test_conflicting_key_and_mixed_versions(self):
        a = make(self.root / "a.db", [(1, 1, 20, config(20, 1), 1)])
        conflict = make(self.root / "c.db", [(1, 1, 20, config(20, 2), 1)])
        with self.assertRaises(pipeline_cache.CacheError):
            pipeline_cache.merge(self.root / "out.db", [a, conflict])
        old = make(self.root / "old.db", [(1, 5, 19, config(19, 5), 1), (0, 6, 2, config(2, 6), 1)])
        with self.assertRaises(pipeline_cache.CacheError):
            pipeline_cache.merge(self.root / "out.db", [a, old])
        report = pipeline_cache.merge(self.root / "out.db", [a, old], drop_older=True)
        self.assertEqual((report["rows"], report["dropped_older_config_versions"]), (2, 1))

    def test_package_ships_declared_cache_with_receipt(self):
        title = self.root / "title"
        (title / "runtime").mkdir(parents=True)
        source = title / "runtime" / "initial_pipeline_cache.db"
        pipeline_cache.merge(source, [make(self.root / "a.db", [(1, 1, 20, config(20, 1), 1)])])
        binary = self.root / "stage" / "runtime" / "bin"
        binary.mkdir(parents=True)
        profile = {"application": {"pipeline_cache": "runtime/initial_pipeline_cache.db"}}
        receipt = title_package.stage_pipeline_cache(title, profile, binary, runtime_abi=self.abi)
        shipped = binary / "initial_pipeline_cache.db"
        self.assertEqual(shipped.read_bytes(), source.read_bytes())
        self.assertEqual(receipt["path"], "runtime/bin/initial_pipeline_cache.db")
        self.assertEqual(receipt["sha256"], pipeline_cache.digest(shipped))
        self.assertEqual(receipt["rows"], 1)
        json.dumps(receipt)
        self.assertIsNone(title_package.stage_pipeline_cache(title, {"application": {}}, binary))
        with self.assertRaises(ValueError):
            title_package.stage_pipeline_cache(title, {"application": {"pipeline_cache": "../a.db"}}, binary)

    def test_manifest_round_trip_compile_and_lf_are_deterministic(self):
        a = make(self.root / "a.db", [(1, -2, 20, config(20, 1), 7)])
        b = make(self.root / "b.db", [(0, 1, 2, config(2, 2), 3), (1, -2, 20, config(20, 1), 5)])
        first, second = self.root / "one.json", self.root / "two.json"
        report = pipeline_cache.export_manifest(first, [a, b], self.profile, runtime_abi=self.abi)
        pipeline_cache.export_manifest(second, [b, a], self.profile, runtime_abi=self.abi)
        self.assertEqual(first.read_bytes(), second.read_bytes())
        self.assertNotIn(b"\r", first.read_bytes())
        self.assertTrue(first.read_bytes().endswith(b"\n"))
        self.assertEqual(json.loads(first.read_text())["renderer_recipe_abi"], self.abi)
        rows = pipeline_cache.read_manifest(first, self.profile, runtime_abi=self.abi)
        self.assertEqual(rows, [(0, 1, 2, config(2, 2), 3), (1, -2, 20, config(20, 1), 5)])
        output = self.root / "compiled.db"
        compiled = pipeline_cache.compile_manifest(first, output, self.profile, runtime_abi=self.abi)
        self.assertEqual(pipeline_cache.read(output), rows)
        self.assertEqual(compiled["manifest_sha256"], report["sha256"])
        self.assertEqual(compiled["renderer_recipe_abi"], self.abi)

    def test_manifest_rejects_target_format_keys_and_missing_abi(self):
        manifest = self.manifest()
        original = json.loads(manifest.read_text())
        for change in (lambda doc: doc.update(version=2),
                       lambda doc: doc["target"].update(revision=1),
                       lambda doc: doc["pipelines"][0].update(hash="xyz"),
                       lambda doc: doc.pop("renderer_recipe_abi"),
                       lambda doc: doc["pipelines"][0].update(config="invalid")):
            document = json.loads(json.dumps(original))
            change(document)
            manifest.write_text(json.dumps(document))
            with self.subTest(document=document.get("version")), self.assertRaises(pipeline_cache.CacheError):
                pipeline_cache.read_manifest(manifest, self.profile, runtime_abi=self.abi)

    def test_runtime_abi_mismatch_fails_before_replacing_output(self):
        manifest = self.manifest()
        destination = self.root / "existing.db"
        destination.write_bytes(b"preserve previous output")
        for field in ("config_version", "config_size"):
            other = abi()
            other["types"][3][field] += 1  # Even an absent recipe type is part of the runtime identity.
            with self.subTest(field=field), self.assertRaisesRegex(pipeline_cache.CacheError, "differs from the runtime"):
                pipeline_cache.compile_manifest(manifest, destination, self.profile, runtime_abi=other)
            self.assertEqual(destination.read_bytes(), b"preserve previous output")
        document = json.loads(manifest.read_text())
        document["renderer_recipe_abi"]["types"][1]["config_size"] += 4
        manifest.write_text(json.dumps(document))
        with self.assertRaisesRegex(pipeline_cache.CacheError, "does not match runtime"):
            pipeline_cache.read_manifest(manifest, self.profile, runtime_abi=document["renderer_recipe_abi"])

    def test_export_rejects_rows_that_do_not_match_renderer(self):
        source = make(self.root / "old.db", [(1, 1, 19, config(19, 1), 1)])
        with self.assertRaisesRegex(pipeline_cache.CacheError, "does not match runtime"):
            pipeline_cache.export_manifest(self.root / "out.json", [source], self.profile, runtime_abi=self.abi)
        self.assertFalse((self.root / "out.json").exists())

    def test_merge_profile_preserves_existing_rows_and_reads_matching_store_only(self):
        title = self.root / "title.json"
        title.write_text(json.dumps(self.profile))
        manifest = self.manifest("existing.json")
        directory = self.root / "profile"
        learned = pipeline_cache.recipe_store(directory / "display-cache", self.abi)
        learned.parent.mkdir(parents=True)
        make(learned, [(1, -2, 20, config(20, 1), 2), (1, 8, 20, config(20, 2), 4)])
        original = learned.read_bytes()
        # An unrelated ABI store is retained, but must never enter this manifest.
        stale = directory / "display-cache/recipes-v1-stale/pipeline_cache.db"
        stale.parent.mkdir()
        stale.write_bytes(b"not a compatible database")
        report = pipeline_cache.merge_profile(manifest, directory, title, manifest=manifest, runtime_abi=self.abi)
        self.assertEqual((report["rows"], report["added"]), (2, 1))
        self.assertEqual(learned.read_bytes(), original)
        self.assertEqual(pipeline_cache.read_manifest(manifest, self.profile, runtime_abi=self.abi),
                         [(1, -2, 20, config(20, 1), 2), (1, 8, 20, config(20, 2), 4)])
        portable = self.root / "learned-recipes.json"
        pipeline_cache.export_learned(portable, directory / "display-cache", self.profile, self.abi)
        self.assertEqual(pipeline_cache.read_manifest(portable, self.profile, runtime_abi=self.abi), pipeline_cache.read(learned))
        combined = self.root / "combined.json"
        pipeline_cache.export_manifest(combined, [portable, manifest], self.profile, runtime_abi=self.abi)
        self.assertEqual(combined.read_bytes(), manifest.read_bytes())
        self.assertIsNone(pipeline_cache.export_learned(portable, self.root / "absent", self.profile, self.abi))

    def test_development_firmware_recipes_use_original_ipl_identity(self):
        profile = {"input": {"kind": "ipl", "sha256": "b" * 64, "size": 2097152}, "application": {}}
        source = make(self.root / "firmware.db", [(0, 1, 2, config(2, 1), 1)])
        manifest = self.root / "firmware.json"
        pipeline_cache.export_manifest(manifest, [source], profile, runtime_abi=self.abi)
        self.assertEqual(json.loads(manifest.read_text())["target"], profile["input"])
        self.assertEqual(pipeline_cache.read_manifest(manifest, profile, runtime_abi=self.abi), pipeline_cache.read(source))

    def test_source_seed_is_content_addressed_and_packaged_missing_seed_degrades(self):
        manifest = self.manifest()
        self.profile["application"]["pipeline_manifest"] = manifest.name
        executable = self.root / "runtime/game.exe"
        executable.parent.mkdir()
        directory = self.root / "display-cache"
        with patch.object(title_runtime, "ROOT", self.root), patch.object(title_runtime, "PROFILE", self.profile):
            seed = title_runtime.pipeline_cache_seed(executable, directory, runtime_abi=self.abi)
            self.assertEqual(seed.name, pipeline_cache.digest(manifest) + ".db")
            self.assertEqual(pipeline_cache.read(seed), pipeline_cache.read_manifest(manifest, self.profile, runtime_abi=self.abi))
            stamp = seed.stat().st_mtime_ns
            self.assertEqual(title_runtime.pipeline_cache_seed(executable, directory, runtime_abi=self.abi), seed)
            self.assertEqual(seed.stat().st_mtime_ns, stamp)
            # Mimic a staged engine: it has a marker, with no source manifest.
            staged = self.root / "engine"
            (staged / "tools").mkdir(parents=True)
            (staged / "player-runtime.json").write_text('{"version":1}')
            manifest.unlink()
            with patch.object(title_runtime, "__file__", str(staged / "tools/title_runtime.py")):
                self.assertIsNone(title_runtime.pipeline_cache_seed(executable, directory))
                packaged = executable.with_name(title_runtime.PIPELINE_CACHE_SEED)
                packaged.write_bytes(b"seed takes precedence")
                self.assertEqual(title_runtime.pipeline_cache_seed(executable, directory), packaged)

    def test_package_checks_built_abi_and_manifest_rows(self):
        manifest = self.manifest()
        self.profile["application"]["pipeline_manifest"] = manifest.name
        binary = self.root / "bin"
        binary.mkdir()
        with self.assertRaisesRegex(ValueError, "record its renderer recipe ABI"):
            title_package.stage_pipeline_cache(self.root, self.profile, binary)
        receipt = title_package.stage_pipeline_cache(self.root, self.profile, binary, runtime_abi=self.abi)
        self.assertEqual(receipt["renderer_recipe_abi"], self.abi)
        incompatible = abi()
        incompatible["types"][1]["config_version"] += 1
        with self.assertRaises(pipeline_cache.CacheError):
            title_package.stage_pipeline_cache(self.root, self.profile, binary, runtime_abi=incompatible)

    def test_staged_local_manifest_prepares_seed_and_checks_built_abi(self):
        manifest = self.manifest()
        self.profile["application"]["pipeline_manifest"] = manifest.name
        staged = self.root / "engine"
        (staged / "tools").mkdir(parents=True)
        (staged / "player-runtime.json").write_text('{"version":1}')
        executable = self.root / "runtime/game.exe"
        directory = self.root / "fresh-profile/display-cache"
        with (patch.object(title_runtime, "ROOT", self.root),
              patch.object(title_runtime, "PROFILE", self.profile),
              patch.object(title_runtime, "__file__", str(staged / "tools/title_runtime.py"))):
            seed = title_runtime.pipeline_cache_seed(executable, directory, runtime_abi=self.abi)
            self.assertTrue(seed.is_file())
            self.assertEqual(seed.name, pipeline_cache.digest(manifest) + ".db")
            self.assertEqual(pipeline_cache.read(seed), pipeline_cache.read_manifest(manifest, self.profile, runtime_abi=self.abi))
            incompatible = abi()
            incompatible["types"][3]["config_version"] += 1
            with self.assertRaises(pipeline_cache.CacheError):
                title_runtime.pipeline_cache_seed(executable, directory, runtime_abi=incompatible)


    def test_seed_rows_follow_the_selected_renderer_mode(self):
        recorded = {**self.abi, "variant": "retail-frame-packets"}
        manifest = self.root / "moded.json"
        pipeline_cache.export_manifest(manifest, [make(self.root / "m.db", [(1, -2, 20, config(20, 1), 7)])],
                                       self.profile, runtime_abi=recorded)
        self.assertEqual(json.loads(manifest.read_text())["renderer_recipe_variant"], "retail-frame-packets")
        other = abi()
        other["types"][1]["config_version"] = 19

        def unused():
            raise AssertionError("modes are consulted only on a mismatch")
        rows, notice = pipeline_cache.select_seed_rows(manifest, self.profile, recorded, variants=unused)
        self.assertEqual((rows, notice), (pipeline_cache.read_manifest(manifest, self.profile, runtime_abi=self.abi), None))
        # Another renderer mode builds and plays without a seed, with one notice.
        rows, notice = pipeline_cache.select_seed_rows(manifest, self.profile, {**other, "variant": "retail"})
        self.assertIsNone(rows)
        self.assertIn("retail-frame-packets", notice)
        rows, notice = pipeline_cache.select_seed_rows(manifest, self.profile, None)
        self.assertIsNone(rows)
        self.assertIn("no portable recipe ABI", notice)
        # The same mode with a different ABI is a stale manifest.
        with self.assertRaisesRegex(pipeline_cache.CacheError, "differs from the runtime"):
            pipeline_cache.select_seed_rows(manifest, self.profile, {**other, "variant": "retail-frame-packets"})
        # A manifest without a recorded mode predates the field, when export
        # wrote only the default mode. No renderer mode table is needed.
        unrecorded = self.manifest("unrecorded.json")
        self.assertNotIn("renderer_recipe_variant", json.loads(unrecorded.read_text()))
        for variants in (None, unused, {"retail": pipeline_cache.validate_abi(other)}):
            with self.subTest(variants=variants):
                rows, notice = pipeline_cache.select_seed_rows(unrecorded, self.profile,
                                                               {**other, "variant": "retail"}, variants=variants)
                self.assertIsNone(rows)
                self.assertIn("recorded for renderer mode retail-frame-packets", notice)
                self.assertIn("this build uses retail", notice)
        self.assertEqual(pipeline_cache.select_seed_rows(unrecorded, self.profile, recorded, variants=unused),
                         (pipeline_cache.read_manifest(unrecorded, self.profile, runtime_abi=self.abi), None))
        # The default mode with a different ABI stays a stale manifest.
        with self.assertRaisesRegex(pipeline_cache.CacheError, "differs from the runtime"):
            pipeline_cache.select_seed_rows(unrecorded, self.profile,
                                            {**other, "variant": pipeline_cache.DEFAULT_RECIPE_VARIANT},
                                            variants=unused)
        invalid = json.loads(unrecorded.read_text())
        invalid["renderer_recipe_variant"] = 3
        unrecorded.write_text(json.dumps(invalid))
        with self.assertRaisesRegex(pipeline_cache.CacheError, "renderer mode"):
            pipeline_cache.select_seed_rows(unrecorded, self.profile, {**other, "variant": "retail"})

    def test_staged_play_of_another_mode_needs_no_renderer_sources(self):
        """A staged launcher carries no native/gx selector; the build receipt
        names the mode and every mode's ABI (staged packet-mode Play failed)."""
        unrecorded = self.manifest()
        self.profile["application"]["pipeline_manifest"] = unrecorded.name
        staged = self.root / "engine"
        (staged / "tools").mkdir(parents=True)
        (staged / "player-runtime.json").write_text('{"version":1}')
        executable = self.root / "runtime/game.exe"
        directory = self.root / "profile/display-cache"
        packet = abi()
        packet["types"][1]["config_version"] = 19
        table = {"retail-frame-packets": self.abi, "packet": pipeline_cache.validate_abi(packet)}

        def no_selector(*_args, **_kwargs):
            raise pipeline_cache.CacheError("initialize the matching renderer recipe ABI selector")
        stderr = io.StringIO()
        with (patch.object(title_runtime, "ROOT", self.root),
              patch.object(title_runtime, "PROFILE", self.profile),
              patch.object(title_runtime, "__file__", str(staged / "tools/title_runtime.py")),
              patch("pipeline_cache.selected_runtime_recipe_abi", side_effect=no_selector),
              patch("sys.stderr", stderr)):
            for known in (table, None):
                with self.subTest(known_variants=known is not None):
                    self.assertIsNone(title_runtime.pipeline_cache_seed(
                        executable, directory, runtime_abi=packet, variant="packet", known_variants=known))
            # The default mode still prepares its seed from the same manifest.
            seed = title_runtime.pipeline_cache_seed(executable, directory, runtime_abi=self.abi,
                                                     variant="retail-frame-packets", known_variants=table)
            self.assertTrue(seed.is_file())
            stale = abi()
            stale["types"][3]["config_version"] += 1
            with self.assertRaisesRegex(pipeline_cache.CacheError, "differs from the runtime"):
                title_runtime.pipeline_cache_seed(executable, directory, runtime_abi=stale,
                                                  variant="retail-frame-packets", known_variants=table)
        notices = stderr.getvalue().splitlines()
        self.assertEqual(len(notices), 2)
        self.assertTrue(all("this build uses packet; starting without prepared graphics recipes" in line
                            for line in notices))

    def test_default_recipe_variant_is_the_renderer_default(self):
        selector = Path(__file__).resolve().parents[1] / "third_party/lle/runtime/native/gx/recipe_abi.py"
        if not selector.is_file():
            self.skipTest("renderer recipe ABI selector is not initialized")
        selected = pipeline_cache.selected_runtime_recipe_abi("retail", True,
                                                              core_source=selector.parents[2])
        self.assertEqual(selected["variant"], pipeline_cache.DEFAULT_RECIPE_VARIANT)

    def test_legacy_seed_is_checked_and_used_by_staged_play(self):
        legacy = self.root / "runtime" / "initial_pipeline_cache.db"
        legacy.parent.mkdir()
        pipeline_cache.merge(legacy, [make(self.root / "a.db", [(1, 1, 20, config(20, 1), 1)])])
        profile = {"disc_id": "GALE01", "revision": 2, "disc_sha256": "a" * 64,
                   "application": {"pipeline_cache": "runtime/initial_pipeline_cache.db"}}
        staged = self.root / "engine"
        (staged / "tools").mkdir(parents=True)
        (staged / "player-runtime.json").write_text('{"version":1}')
        executable = self.root / "bin/game.exe"
        directory = self.root / "display-cache"
        other = abi()
        other["types"][1]["config_version"] = 19
        with (patch.object(title_runtime, "ROOT", self.root),
              patch.object(title_runtime, "PROFILE", profile),
              patch.object(title_runtime, "__file__", str(staged / "tools/title_runtime.py")),
              patch("pipeline_cache.known_recipe_variants",
                    return_value={"retail-frame-packets": self.abi, "retail": pipeline_cache.validate_abi(other)})):
            self.assertEqual(title_runtime.pipeline_cache_seed(executable, directory, runtime_abi=self.abi), legacy)
            self.assertIsNone(title_runtime.pipeline_cache_seed(executable, directory, runtime_abi=other,
                                                                variant="retail"))
            self.assertIsNone(title_runtime.pipeline_cache_seed(executable, directory, portable=False))
            stale = abi()
            stale["types"][1]["config_version"] = 21
            with self.assertRaisesRegex(pipeline_cache.CacheError, "does not match runtime"):
                title_runtime.pipeline_cache_seed(executable, directory, runtime_abi=stale, variant="retail-frame-packets")
            with self.assertRaisesRegex(ValueError, "record its renderer recipe ABI"):
                title_runtime.pipeline_cache_seed(executable, directory)

    def test_cli_resolves_the_title_renderer_mode(self):
        import title_selections
        title = self.root / "title.json"
        title.write_text(json.dumps({**self.profile, "build": {"recipe": "function-native",
                                                                 "selections": {"gx_frame_packets": True}}}))
        source = make(self.root / "observed.db", [(1, 3, 20, config(20, 3), 2)])
        output = self.root / "cli.json"
        seen = []

        def select(profile, selections):
            seen.append(dict(selections))
            return {**self.abi, "variant": "packet"}
        with patch.object(title_selections, "renderer_recipe_selection", side_effect=select), \
                patch("builtins.print"):
            self.assertEqual(pipeline_cache.main(["export", str(output), str(source), "--title", str(title),
                                                  "--selection", "render_pipeline=packet"]), 0)
        self.assertEqual(seen, [{"gx_frame_packets": True, "render_pipeline": "packet"}])
        self.assertEqual(json.loads(output.read_text())["renderer_recipe_variant"], "packet")
        with patch.object(title_selections, "renderer_recipe_selection", return_value=None), \
                patch("sys.stderr"), self.assertRaises(SystemExit) as failed:
            pipeline_cache.main(["compile", str(output), str(self.root / "x.db"), "--title", str(title),
                                 "--selection", "graphics=software"])
        self.assertEqual(failed.exception.code, 2)
        explicit = self.root / "abi.json"
        explicit.write_text(json.dumps(self.abi))
        with patch("sys.stderr"), self.assertRaises(SystemExit):
            pipeline_cache.main(["compile", str(output), str(self.root / "x.db"), "--runtime-abi", str(explicit),
                                 "--selection", "graphics=software"])
        with patch("builtins.print"):
            self.assertEqual(pipeline_cache.main(["compile", str(output), str(self.root / "x.db"),
                                                  "--runtime-abi", str(explicit)]), 0)

    def test_receipt_names_host_stable_recipe_identity(self):
        manifest = self.manifest()
        compiled = pipeline_cache.compile_manifest(manifest, self.root / "seed.db", self.profile, runtime_abi=self.abi)
        self.assertEqual(compiled["recipe_sha256"], pipeline_cache.digest(manifest))
        rows = pipeline_cache.read_manifest(manifest, self.profile, runtime_abi=self.abi)
        self.assertEqual(compiled["rows_sha256"], pipeline_cache.rows_digest(rows))
        # The same recipes in a differently written database keep their identity.
        observed = make(self.root / "observed.db", [(1, -2, 20, config(20, 1), 7)])
        self.assertNotEqual(pipeline_cache.digest(observed), compiled["sha256"])
        self.assertEqual(pipeline_cache.describe(observed)["rows_sha256"], compiled["rows_sha256"])

    def test_release_policy_admits_only_the_cache_tables(self):
        cache = self.root / "initial_pipeline_cache.db"
        pipeline_cache.merge(cache, [make(self.root / "a.db", [(1, 1, 20, config(20, 1), 1)])])
        paths = release_policy.local_paths()
        name = "runtime/bin/initial_pipeline_cache.db"
        with cache.open("rb") as stream:
            self.assertEqual(release_policy.inspect_member(stream, name, path_policy=paths),
                             pipeline_cache.digest(cache))
        with closing(sqlite3.connect(cache)) as db:
            db.execute("CREATE TABLE extra(value BLOB)")
            db.commit()
        for member in (name, "runtime/bin/other.db"):
            with self.subTest(member), cache.open("rb") as stream, self.assertRaises(ValueError):
                release_policy.inspect_member(stream, member, path_policy=paths)


if __name__ == "__main__":
    unittest.main()
