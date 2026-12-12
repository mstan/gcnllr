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
    python tools/pipeline_cache.py export MANIFEST INPUT [INPUT ...] --title TITLE
    python tools/pipeline_cache.py compile MANIFEST OUTPUT [--title TITLE]
    python tools/pipeline_cache.py merge-profile MANIFEST PROFILE --title TITLE

export, compile and merge-profile use the renderer recipe ABI of the title's
selected renderer mode (its build.selections, replaced by --selection
NAME=VALUE as on the build entry); --runtime-abi FILE names one explicitly.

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
import subprocess
import sys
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
ABI_FORMAT = "gcnllr.renderer-recipe-abi"


class CacheError(ValueError):
    pass


def validate_abi(value: dict) -> dict:
    """Validate the complete renderer contract, including disabled types."""
    try:
        if (value["format"] != ABI_FORMAT or value["version"] != 1 or
                value["schema"] != SCHEMA or value["endianness"] != "little"):
            raise ValueError("unsupported renderer recipe ABI")
        types = value["types"]
        if not isinstance(types, list) or len(types) != len(TYPES):
            raise ValueError("renderer recipe ABI must describe every pipeline type")
        found = {}
        for entry in types:
            kind, version, size = (entry[name] for name in ("type", "config_version", "config_size"))
            if (any(type(item) is not int for item in (kind, version, size)) or kind not in TYPES or
                    kind in found or not 0 <= version <= U32 or not 0 <= size <= U32 or
                    ((version == 0 or size == 0) and (version, size) != (0, 0)) or
                    (size != 0 and size < 4)):
                raise ValueError("invalid renderer recipe type")
            found[kind] = {"type": kind, "config_version": version, "config_size": size}
        return {"format": ABI_FORMAT, "version": 1, "schema": SCHEMA, "endianness": "little",
                "types": [found[kind] for kind in TYPES]}
    except (KeyError, TypeError, ValueError) as error:
        raise CacheError(f"invalid renderer recipe ABI: {error}") from error


def runtime_recipe_abi(source: Path | dict | None = None) -> dict:
    """Read renderer-owned metadata; never infer compatibility from seed rows."""
    if isinstance(source, dict):
        return validate_abi(source)
    if source is None:
        from shared_tools import ROOT as shared_tool_root
        source = shared_tool_root.parent / "native/gx/recipe_abi.json"
    try:
        return validate_abi(json.loads(Path(source).read_text(encoding="utf-8")))
    except (OSError, ValueError) as error:
        raise CacheError(f"{source}: cannot read renderer recipe ABI: {error}") from error


def selected_runtime_recipe_abi(render_pipeline: str, gpu_frame_packets: bool, *,
                                core_source: Path | None = None) -> dict:
    """Ask the renderer for its selected ABI and metadata source identity."""
    if type(gpu_frame_packets) is not bool:
        raise CacheError("The frame-packet recipe ABI selection must be a boolean")
    if core_source is None:
        from shared_tools import ROOT as shared_tool_root
        core_source = shared_tool_root.parent
    selector = core_source / "native/gx/recipe_abi.py"
    if not selector.is_file():
        raise CacheError(f"{selector}: initialize the matching renderer recipe ABI selector")
    try:
        document = json.loads(subprocess.check_output(
            [sys.executable, "-B", str(selector), "--render-pipeline", render_pipeline,
             "--gpu-frame-packets", "ON" if gpu_frame_packets else "OFF"], text=True))
        validate_abi(document)
        if not isinstance(document.get("variant"), str) or not document.get("source_sha256"):
            raise ValueError("renderer recipe ABI lacks its selected source identity")
        return document
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        raise CacheError(f"{selector}: cannot select renderer recipe ABI: {error}") from error


def configured_recipe_abi(path: Path, selected: dict) -> dict:
    """Use the configured contract only when it matches the selected sources."""
    try:
        configured = json.loads(path.read_text(encoding="utf-8"))
    except (OSError, ValueError) as error:
        raise CacheError(f"{path}: cannot read configured renderer recipe ABI: {error}") from error
    if configured != selected:
        raise CacheError(f"{path}: configured renderer recipe ABI or sources differ from the build selection")
    return validate_abi(configured)


def validate_recipe_abi(path: Path, rows: list[tuple], abi: dict) -> None:
    for kind, key, version, config, _ in rows:
        expected = abi["types"][kind]
        if (version, len(config)) != (expected["config_version"], expected["config_size"]):
            raise CacheError(f"{path}: {TYPES[kind]}/{key} recipe ABI v{version}/{len(config)} "
                             f"does not match runtime v{expected['config_version']}/{expected['config_size']}; "
                             "re-export recipes with the matching renderer")


def rows_fit(rows: list[tuple], abi: dict) -> bool:
    return all((version, len(config)) == (abi["types"][kind]["config_version"], abi["types"][kind]["config_size"])
               for kind, _, version, config, _ in rows)


# The renderer's default mode, and the only one export wrote before manifests
# recorded "renderer_recipe_variant".
DEFAULT_RECIPE_VARIANT = "retail-frame-packets"


def known_recipe_variants(core_source: Path | None = None) -> dict:
    """Every renderer mode's complete recipe ABI, from the renderer's selector."""
    variants = {}
    for render_pipeline, packets in (("retail", True), ("retail", False), ("packet", False)):
        selected = selected_runtime_recipe_abi(render_pipeline, packets, core_source=core_source)
        variants[selected["variant"]] = validate_abi(selected)
    return variants


def select_seed_rows(path: Path, profile: dict | None, selected: dict | None, *, legacy: bool = False,
                     variants=None) -> tuple[list[tuple] | None, str | None]:
    """Rows to prepare for the selected renderer mode, or None and one notice.

    Recipes recorded for another renderer mode, or a mode without portable
    recipes, are skipped: build and Play proceed without a seed. Recipes for
    the selected mode whose ABI differs are stale and fail. `selected` may
    carry the selector's "variant". A manifest without
    "renderer_recipe_variant" predates the field, when export produced only
    DEFAULT_RECIPE_VARIANT, so it belongs to that mode; no renderer sources are
    needed to decide. A legacy database records no mode; `variants` maps every
    known mode to its ABI (or is a callable returning that map or None,
    consulted only on a mismatch) and the mode whose ABI fits all its rows
    stands in.
    """
    if selected is None:
        return None, (f"{path.name}: the selected renderer mode has no portable recipe ABI; "
                      "starting without prepared graphics recipes")
    abi = validate_abi(selected)
    mode = selected.get("variant")
    if legacy:
        rows = read(path)
        if rows_fit(rows, abi):
            return rows, None
        variants = variants() if callable(variants) else variants
        recorded_mode = next((name for name, value in (variants or {}).items()
                              if name != mode and rows_fit(rows, value)), None)
    else:
        try:
            document = json.loads(path.read_text(encoding="utf-8"))
            recorded = validate_abi(document["renderer_recipe_abi"])
        except (OSError, ValueError, KeyError, TypeError) as error:
            raise CacheError(f"{path}: invalid recipe manifest: {error}") from error
        if recorded == abi:
            return read_manifest(path, profile, runtime_abi=abi), None
        recorded_mode = document.get("renderer_recipe_variant", DEFAULT_RECIPE_VARIANT)
        if not isinstance(recorded_mode, str):
            raise CacheError(f"{path}: invalid recipe manifest renderer mode")
    if recorded_mode is not None and mode is not None and recorded_mode != mode:
        return None, (f"{path.name}: graphics recipes are recorded for renderer mode {recorded_mode}; "
                      f"this build uses {mode}; starting without prepared graphics recipes")
    if legacy:
        validate_recipe_abi(path, rows, abi)
    raise CacheError(f"{path}: manifest renderer recipe ABI differs from the runtime; re-export recipes")


def recipe_store(directory: Path, abi: dict) -> Path:
    """The renderer's full-ABI store identity, independent of manifest coverage."""
    abi = validate_abi(abi)
    identity = "recipes-v1" + "".join(f"-{row['config_version']}-{row['config_size']}" for row in abi["types"])
    return directory / identity / "pipeline_cache.db"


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
    if profile.get("input", {}).get("kind") == "ipl":
        return {name: profile["input"][name] for name in ("kind", "sha256", "size")}
    return {name: profile[name] for name in ("disc_id", "revision", "disc_sha256")}


def read_manifest(path: Path, profile: dict | None = None, *, runtime_abi: dict | Path | None = None) -> list[tuple]:
    try:
        document = json.loads(path.read_text(encoding="utf-8"))
        if document.get("format") != "gcnllr.pipeline-recipes" or document.get("version") != 1:
            raise CacheError(f"{path}: unsupported recipe manifest")
        if profile is not None and document.get("target") != target_identity(profile):
            raise CacheError(f"{path}: recipe manifest belongs to another disc revision")
        abi = runtime_recipe_abi(runtime_abi)
        recorded = validate_abi(document["renderer_recipe_abi"])
        if recorded != abi:
            raise CacheError(f"{path}: manifest renderer recipe ABI differs from the runtime; re-export recipes")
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
        validate_recipe_abi(path, checked, abi)
        return union([(path, checked)])[0]
    except (OSError, ValueError, KeyError, TypeError, AttributeError) as error:
        raise CacheError(f"{path}: invalid recipe manifest: {error}") from error


def _variant(runtime_abi) -> str | None:
    value = runtime_abi.get("variant") if isinstance(runtime_abi, dict) else None
    return value if isinstance(value, str) else None


def _write_manifest(output: Path, rows: list[tuple], profile: dict, abi: dict, notes: dict,
                    variant: str | None = None) -> dict:
    """Commit portable state recipes; database files remain generated outputs."""
    validate_recipe_abi(output, rows, abi)
    document = {"format": "gcnllr.pipeline-recipes", "version": 1,
                "renderer_recipe_abi": abi,
                "target": target_identity(profile), "pipelines": [
                    {"type": kind, "hash": f"{key & ((1 << 64) - 1):016x}",
                     "config_version": version, "config": config.hex(), "first_frame_used": first}
                    for kind, key, version, config, first in rows]}
    if variant is not None:
        # The renderer mode these recipes belong to; another mode skips them.
        document["renderer_recipe_variant"] = variant
    output.parent.mkdir(parents=True, exist_ok=True)
    handle, temporary = tempfile.mkstemp(prefix=output.name + ".", suffix=".pending", dir=output.parent)
    os.close(handle)
    pending = Path(temporary)
    try:
        pending.write_text(json.dumps(document, indent=2, sort_keys=True) + "\n", encoding="utf-8", newline="\n")
        pending.replace(output)
    finally:
        pending.unlink(missing_ok=True)
    return {"output": str(output), "sha256": digest(output), "rows": len(rows),
            "pipelines": counts(rows), **notes}


def export_manifest(output: Path, inputs: list[Path], profile: dict, *, drop_older: bool = False,
                    runtime_abi: dict | Path | None = None) -> dict:
    """Commit portable state recipes; database files remain generated outputs."""
    abi = runtime_recipe_abi(runtime_abi)
    sources = [(path, read_manifest(path, profile, runtime_abi=abi) if path.suffix.lower() == ".json" else read(path))
               for path in inputs]
    rows, notes = union(sources, drop_older=drop_older)
    return _write_manifest(output, rows, profile, abi, notes, _variant(runtime_abi))


def compile_manifest(source: Path, output: Path, profile: dict | None = None, *,
                     runtime_abi: dict | Path | None = None) -> dict:
    abi = runtime_recipe_abi(runtime_abi)
    rows = read_manifest(source, profile, runtime_abi=abi)
    write(output, rows)
    # The database bytes depend on the host's SQLite library (its header records
    # the writer's version). The manifest hash and canonical rows are the
    # host-stable recipe identity.
    return {**describe(output), "recipe_sha256": digest(source), "manifest_sha256": digest(source),
            "renderer_recipe_abi": abi}


def merge_profile(output: Path, directory: Path, title: Path, *, runtime_abi: dict | Path | None = None,
                  manifest: Path | None = None) -> dict:
    """Union a title manifest with a profile's matching learned store, read-only."""
    profile = json.loads(title.read_text(encoding="utf-8"))
    abi = runtime_recipe_abi(runtime_abi)
    if manifest is None:
        declared = profile["application"].get("pipeline_manifest")
        if not declared:
            raise CacheError("title does not declare application.pipeline_manifest")
        manifest = (title.parent / declared).resolve(strict=True)
        if not manifest.is_relative_to(title.parent.resolve()):
            raise CacheError("the recipe manifest must be inside the title")
    learned = recipe_store(directory / "display-cache", abi)
    sources = [(manifest, read_manifest(manifest, profile, runtime_abi=abi)), (learned, read(learned))]
    rows, notes = union(sources)
    before = {(kind, key) for kind, key, *_ in sources[0][1]}
    return _write_manifest(output, rows, profile, abi,
                           {**notes, "added": len({(kind, key) for kind, key, *_ in rows} - before)},
                           _variant(runtime_abi))


def export_learned(output: Path, directory: Path, profile: dict, abi: dict, variant: str | None = None) -> dict | None:
    """Portable development-session output after the renderer has closed SQLite."""
    store = recipe_store(directory, abi)
    if not store.is_file():
        return None
    return export_manifest(output, [store], profile,
                           runtime_abi={**abi, "variant": variant} if variant else abi)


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
    # hashlib.file_digest is Python 3.11+; the build accepts Python 3.10.
    value = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1 << 20), b""):
            value.update(block)
    return value.hexdigest()


def rows_digest(rows: list[tuple]) -> str:
    """Host-independent identity of recipe rows, whatever database holds them."""
    value = hashlib.sha256()
    for kind, key, version, config, first in sorted(rows, key=lambda row: (row[0], row[1])):
        value.update(f"{kind} {key & ((1 << 64) - 1):016x} {version} {first} {config.hex()}\n".encode("ascii"))
    return value.hexdigest()


def describe(path: Path) -> dict:
    """Validated identity of one cache for package receipts. sha256 names the
    database bytes (host SQLite dependent); rows_sha256 names its recipes."""
    rows = read(path)
    return {"sha256": digest(path), "bytes": path.stat().st_size, "schema": SCHEMA,
            "rows": len(rows), "pipelines": counts(rows), "rows_sha256": rows_digest(rows)}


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


def cli_recipe_abi(args) -> dict | None:
    """--runtime-abi, else the title's selected renderer mode, else the default."""
    if args.runtime_abi is not None:
        if args.selection:
            raise CacheError("--runtime-abi names the contract; do not combine it with --selection")
        try:
            document = json.loads(args.runtime_abi.read_text(encoding="utf-8"))
        except (OSError, ValueError) as error:
            raise CacheError(f"{args.runtime_abi}: cannot read renderer recipe ABI: {error}") from error
        validate_abi(document)
        return document
    if args.title is None:
        if args.selection:
            raise CacheError("--selection needs --title")
        return None
    import title_selections
    try:
        profile = json.loads(args.title.read_text(encoding="utf-8"))
        selections = {**title_selections.declared(profile), **title_selections.overrides(args.selection)}
        selected = title_selections.renderer_recipe_selection(profile, selections)
    except (OSError, KeyError) as error:
        raise CacheError(f"{args.title}: cannot resolve the selected renderer mode: {error}") from error
    except ValueError as error:
        raise CacheError(str(error)) from error
    if selected is None:
        raise CacheError("the selected renderer mode has no portable recipe ABI")
    return selected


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
    learning = commands.add_parser("merge-profile", help="merge a profile's learned recipes into a title manifest")
    learning.add_argument("output", type=Path)
    learning.add_argument("profile", type=Path)
    learning.add_argument("--title", type=Path, required=True)
    learning.add_argument("--manifest", type=Path, help="explicit existing manifest instead of the title declaration")
    for command in (exporting, compiling, learning):
        command.add_argument("--runtime-abi", type=Path,
                             help="renderer-produced ABI metadata, overriding the title's selected renderer mode")
        command.add_argument("--selection", action="append", metavar="NAME=VALUE",
                             help="replace one title build selection when resolving the renderer mode")
    args = parser.parse_args(argv)
    try:
        if args.command in ("export", "compile", "merge-profile"):
            args.runtime_abi = cli_recipe_abi(args)
        if args.command == "merge":
            report = merge(args.output, args.inputs, drop_older=args.drop_older_config_versions)
        elif args.command == "inspect":
            report = describe(args.cache)
        elif args.command == "export":
            report = export_manifest(args.output, args.inputs, json.loads(args.title.read_text(encoding="utf-8")),
                                     drop_older=args.drop_older_config_versions, runtime_abi=args.runtime_abi)
        elif args.command == "merge-profile":
            report = merge_profile(args.output, args.profile, args.title,
                                   runtime_abi=args.runtime_abi, manifest=args.manifest)
        else:
            profile = json.loads(args.title.read_text(encoding="utf-8")) if args.title else None
            report = compile_manifest(args.manifest, args.output, profile, runtime_abi=args.runtime_abi)
    except CacheError as error:
        parser.exit(2, f"pipeline cache: {error}\n")
    print(json.dumps(report, indent=2))
    return 0


if __name__ == "__main__":
    # Keep the standalone tool usable with Python's isolated mode while loading
    # only its explicitly adjacent shared metadata helper.
    import sys
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    raise SystemExit(main())
