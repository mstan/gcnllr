# SPDX-License-Identifier: MIT
"""Build a title's bundled initial pipeline cache from Play-session caches.

Aurora records every render pipeline a session uses in the profile's
display-cache/pipeline_cache.db. A row holds one fixed-size pipeline
configuration (render state and shader selection), its key and the first
frame that used it; no compiled driver code, paths or game assets. A package
ships the title's merged cache as runtime/bin/initial_pipeline_cache.db and
Aurora prepares its known pipelines before gameplay when Play starts.

    python tools/pipeline_cache.py merge OUTPUT INPUT [INPUT ...]
    python tools/pipeline_cache.py inspect CACHE

merge unions rows by (type, hash), keeps the earliest first frame, and writes
rows in a fixed order to a rollback-journal database that a read-only open
accepts. It refuses another cache schema, rows that are not well formed, a
key whose configuration differs between inputs, and inputs whose
configuration versions differ for one pipeline type unless
--drop-older-config-versions is given. OUTPUT may also be an input.
"""
from __future__ import annotations
import argparse
from contextlib import closing
import hashlib
import json
import os
from pathlib import Path
import sqlite3
import struct
import tempfile

SCHEMA = 1
# Aurora's pipeline cache schema 1 (lib/gfx/pipeline_cache.cpp).
DDL = (
    "CREATE TABLE aurora_schema(value INTEGER)",
    "CREATE TABLE pipeline_cache (\n"
    "  type INTEGER NOT NULL,\n"
    "  hash INTEGER NOT NULL,\n"
    "  config_version INTEGER NOT NULL,\n"
    "  config_size INTEGER NOT NULL,\n"
    "  config BLOB NOT NULL,\n"
    "  first_frame_used INTEGER NOT NULL,\n"
    "  PRIMARY KEY (type, hash)\n"
    ")",
    "CREATE INDEX pipeline_cache_load_order_idx\n"
    "  ON pipeline_cache(type, config_version, first_frame_used)",
)
COLUMNS = ("type", "hash", "config_version", "config_size", "config", "first_frame_used")
TYPES = {0: "clear", 1: "gx", 2: "rml", 3: "gxcore"}
U32 = 0xFFFFFFFF


class CacheError(ValueError):
    pass


def _open(path: Path) -> sqlite3.Connection:
    if not path.is_file():
        raise CacheError(f"{path}: no such pipeline cache")
    return sqlite3.connect(path.resolve().as_uri() + "?mode=ro", uri=True)


def read(path: Path) -> list[tuple]:
    """Validated rows of one cache: (type, hash, config_version, config, first_frame_used)."""
    try:
        with closing(_open(path)) as db:
            tables = {name for (name,) in db.execute("SELECT name FROM sqlite_master WHERE type='table'")}
            if not {"aurora_schema", "pipeline_cache"} <= tables:
                raise CacheError(f"{path}: not an Aurora pipeline cache")
            schema = [value for (value,) in db.execute("SELECT value FROM aurora_schema")]
            if schema != [SCHEMA]:
                raise CacheError(f"{path}: pipeline cache schema {schema} is not {SCHEMA}")
            columns = tuple(row[1] for row in db.execute("PRAGMA table_info(pipeline_cache)"))
            if columns != COLUMNS:
                raise CacheError(f"{path}: unexpected pipeline_cache columns {columns}")
            rows = db.execute("SELECT type, hash, config_version, config_size, config, first_frame_used "
                              "FROM pipeline_cache").fetchall()
    except sqlite3.Error as error:
        raise CacheError(f"{path}: {error}") from error
    return validate_rows(path, rows)


def validate_rows(path: Path, rows: list[tuple]) -> list[tuple]:
    """Shared validation for observed databases and portable JSON recipes."""
    result, sizes = [], {}
    for kind, key, version, size, config, first in rows:
        if (not all(isinstance(value, int) for value in (kind, key, version, size, first))
                or not isinstance(config, bytes)):
            raise CacheError(f"{path}: row {kind}/{key} has wrong column types")
        if kind not in TYPES or not 0 <= version <= U32 or not 0 <= first <= U32:
            raise CacheError(f"{path}: row {kind}/{key} is out of range")
        # Each configuration starts with its own version, which load requires.
        if size != len(config) or size < 4 or struct.unpack_from("<I", config)[0] != version:
            raise CacheError(f"{path}: row {kind}/{key} configuration does not match its header")
        if sizes.setdefault((kind, version), size) != size:
            raise CacheError(f"{path}: {TYPES[kind]} version {version} has differing configuration sizes")
        result.append((kind, key, version, config, first))
    return result


def target_identity(profile: dict) -> dict:
    return {name: profile[name] for name in ("disc_id", "revision", "disc_sha256")}


def read_manifest(path: Path, profile: dict | None = None) -> list[tuple]:
    try:
        document = json.loads(path.read_text(encoding="utf-8"))
        if document.get("format") != "gcnllr.pipeline-recipes" or document.get("version") != 1:
            raise CacheError(f"{path}: unsupported recipe manifest")
        if profile is not None and document.get("target") != target_identity(profile):
            raise CacheError(f"{path}: recipe manifest belongs to another disc revision")
        rows = []
        for entry in document["pipelines"]:
            key = entry["hash"]
            if not isinstance(key, str) or len(key) != 16 or any(c not in "0123456789abcdef" for c in key):
                raise CacheError(f"{path}: expected a 64-bit pipeline key")
            key = int(key, 16)
            if key >= 1 << 63:
                key -= 1 << 64
            config = bytes.fromhex(entry["config"])
            rows.append((entry["type"], key, entry["config_version"], len(config), config,
                         entry["first_frame_used"]))
        checked = validate_rows(path, rows)
        return union([(path, checked)])[0]
    except (OSError, ValueError, KeyError, TypeError, AttributeError) as error:
        raise CacheError(f"{path}: invalid recipe manifest: {error}") from error


def export_manifest(output: Path, inputs: list[Path], profile: dict, *, drop_older: bool = False) -> dict:
    """Commit portable state recipes; database files remain generated outputs."""
    rows, notes = union([(path, read(path)) for path in inputs], drop_older=drop_older)
    document = {"format": "gcnllr.pipeline-recipes", "version": 1,
                "target": target_identity(profile), "pipelines": [
                    {"type": kind, "hash": f"{key & ((1 << 64) - 1):016x}",
                     "config_version": version, "config": config.hex(), "first_frame_used": first}
                    for kind, key, version, config, first in rows]}
    output.parent.mkdir(parents=True, exist_ok=True)
    handle, temporary = tempfile.mkstemp(prefix=output.name + ".", suffix=".pending", dir=output.parent)
    os.close(handle)
    pending = Path(temporary)
    try:
        pending.write_text(json.dumps(document, indent=2, sort_keys=True) + "\n", encoding="utf-8")
        pending.replace(output)
    finally:
        pending.unlink(missing_ok=True)
    return {"output": str(output), "sha256": digest(output), "rows": len(rows),
            "pipelines": counts(rows), **notes}


def compile_manifest(source: Path, output: Path, profile: dict | None = None) -> dict:
    rows = read_manifest(source, profile)
    write(output, rows)
    return {**describe(output), "manifest_sha256": digest(source)}


def counts(rows) -> dict:
    table = {}
    for kind, _, version, _, _ in rows:
        name = f"{TYPES[kind]}:v{version}"
        table[name] = table.get(name, 0) + 1
    return dict(sorted(table.items()))


def union(sources: list[tuple[Path, list[tuple]]], *, drop_older: bool = False) -> tuple[list[tuple], dict]:
    versions = {}
    for path, rows in sources:
        for kind, _, version, _, _ in rows:
            versions.setdefault(kind, set()).add(version)
    newest = {kind: max(found) for kind, found in versions.items()}
    mixed = {TYPES[kind]: sorted(found) for kind, found in versions.items() if len(found) > 1}
    if mixed and not drop_older:
        raise CacheError(f"inputs use differing configuration versions {mixed}; "
                         "merge caches from one runtime or pass --drop-older-config-versions")
    merged, dropped = {}, 0
    for path, rows in sources:
        for kind, key, version, config, first in rows:
            if version != newest[kind]:
                dropped += 1
                continue
            previous = merged.get((kind, key))
            if previous is None:
                merged[(kind, key)] = (kind, key, version, config, first)
            elif previous[3] != config:
                raise CacheError(f"{path}: key {TYPES[kind]}/{key} names a different configuration")
            elif first < previous[4]:
                merged[(kind, key)] = (kind, key, version, config, first)
    ordered = sorted(merged.values(), key=lambda row: (row[0], row[2], row[4], row[1]))
    return ordered, {"dropped_older_config_versions": dropped}


def write(path: Path, rows: list[tuple]) -> None:
    """Write rows in load order to a new database, then replace path."""
    path.parent.mkdir(parents=True, exist_ok=True)
    handle, temporary = tempfile.mkstemp(prefix=path.name + ".", suffix=".tmp", dir=path.parent)
    os.close(handle)
    pending = Path(temporary)
    try:
        pending.unlink()
        with closing(sqlite3.connect(pending, isolation_level=None)) as db:
            db.execute("PRAGMA page_size=4096")
            db.execute("PRAGMA journal_mode=DELETE")
            db.execute("BEGIN")
            for statement in DDL:
                db.execute(statement)
            db.execute("INSERT INTO aurora_schema(value) VALUES (?)", (SCHEMA,))
            db.executemany("INSERT INTO pipeline_cache VALUES (?, ?, ?, ?, ?, ?)",
                           [(kind, key, version, len(config), config, first)
                            for kind, key, version, config, first in rows])
            db.execute("COMMIT")
            db.execute("VACUUM")
        pending.replace(path)
    finally:
        pending.unlink(missing_ok=True)


def digest(path: Path) -> str:
    with path.open("rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def describe(path: Path) -> dict:
    """Validated identity of one cache for package receipts."""
    rows = read(path)
    return {"sha256": digest(path), "bytes": path.stat().st_size, "schema": SCHEMA,
            "rows": len(rows), "pipelines": counts(rows)}


def merge(output: Path, inputs: list[Path], *, drop_older: bool = False) -> dict:
    if not inputs:
        raise CacheError("merge needs at least one input cache")
    sources = [(path, read(path)) for path in inputs]
    rows, notes = union(sources, drop_older=drop_older)
    grown = output.is_file() and any(path.resolve() == output.resolve() for path in inputs)
    previous = {(kind, key) for kind, key, *_ in read(output)} if grown else set()
    write(output, rows)
    report = {"output": str(output), "inputs": [{"path": str(path), "rows": len(found), "pipelines": counts(found)}
                                                for path, found in sources],
              **describe(output), **notes}
    if grown:
        report["added"] = len({(kind, key) for kind, key, *_ in rows} - previous)
    return report


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    commands = parser.add_subparsers(dest="command", required=True)
    merging = commands.add_parser("merge", help="union session caches into one bundled cache")
    merging.add_argument("output", type=Path)
    merging.add_argument("inputs", type=Path, nargs="+")
    merging.add_argument("--drop-older-config-versions", action="store_true",
                         help="keep only the newest configuration version of each pipeline type")
    inspecting = commands.add_parser("inspect", help="validate one cache and print its counts")
    inspecting.add_argument("cache", type=Path)
    exporting = commands.add_parser("export", help="write reproducible portable JSON recipes from observed caches")
    exporting.add_argument("output", type=Path)
    exporting.add_argument("inputs", type=Path, nargs="+")
    exporting.add_argument("--title", type=Path, required=True)
    exporting.add_argument("--drop-older-config-versions", action="store_true")
    compiling = commands.add_parser("compile", help="build a SQLite preparation cache from portable JSON recipes")
    compiling.add_argument("manifest", type=Path)
    compiling.add_argument("output", type=Path)
    compiling.add_argument("--title", type=Path)
    args = parser.parse_args(argv)
    try:
        if args.command == "merge":
            report = merge(args.output, args.inputs, drop_older=args.drop_older_config_versions)
        elif args.command == "inspect":
            report = describe(args.cache)
        elif args.command == "export":
            report = export_manifest(args.output, args.inputs, json.loads(args.title.read_text(encoding="utf-8")),
                                     drop_older=args.drop_older_config_versions)
        else:
            profile = json.loads(args.title.read_text(encoding="utf-8")) if args.title else None
            report = compile_manifest(args.manifest, args.output, profile)
    except CacheError as error:
        parser.exit(2, f"pipeline cache: {error}\n")
    print(json.dumps(report, indent=2))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
