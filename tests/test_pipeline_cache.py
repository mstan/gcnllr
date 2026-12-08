# SPDX-License-Identifier: MIT
import json
from pathlib import Path
import sqlite3
import struct
import sys
import tempfile
import unittest
from contextlib import closing

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "tools"))
import pipeline_cache
import release_policy
import title_package


def config(version, marker, size=32):
    return struct.pack("<I", version) + bytes([marker]) * (size - 4)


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

    def tearDown(self):
        self.directory.cleanup()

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
        receipt = title_package.stage_pipeline_cache(title, profile, binary)
        shipped = binary / "initial_pipeline_cache.db"
        self.assertEqual(shipped.read_bytes(), source.read_bytes())
        self.assertEqual(receipt["path"], "runtime/bin/initial_pipeline_cache.db")
        self.assertEqual(receipt["sha256"], pipeline_cache.digest(shipped))
        self.assertEqual(receipt["rows"], 1)
        json.dumps(receipt)
        self.assertIsNone(title_package.stage_pipeline_cache(title, {"application": {}}, binary))
        with self.assertRaises(ValueError):
            title_package.stage_pipeline_cache(title, {"application": {"pipeline_cache": "../a.db"}}, binary)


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
