# SPDX-License-Identifier: MIT
"""Opt-in shared compiled-object cache for title builds.

`title.py build --object-cache DIR` (or GCNLLR_OBJECT_CACHE) routes every C/C++
compile of the native application, its firmware library and the launcher
through ccache with one cache directory that several work roots and clones may
share. Without the option nothing changes: no launcher, no ccache variables.

Exactness rules:
- The compiler identity is the content of the drivers and the internal
  programs they run (cc1, cc1plus, as) plus their version text, not mtimes.
- Generated guest code (the firmware and apploader chunk libraries and the
  function-native executable sources) is hashed with CCACHE_BASEDIR set to the work root, so
  work-root paths become relative and other work roots hit. Those units use no
  __FILE__/__DATE__/__TIME__, and GCC writes only the source basename into a
  COFF object, so a relative compile is byte-identical to an absolute one.
- Every other target keeps absolute paths: their __FILE__ strings and debug
  paths are exactly what an uncached build produces. They still go through the
  cache, which hits when the same work root rebuilds them.
- ccache's own temporal-macro and compiler-option checks stay at their strict
  defaults; inherited CCACHE_* settings are removed.
Each build writes its own ccache stats log, so the receipt's hit/miss counts
belong to that build even while other builds share the cache.
"""
import hashlib
import os
import re
import shutil
import subprocess
from pathlib import Path

ENVIRONMENT = "GCNLLR_OBJECT_CACHE"
SIZE_ENVIRONMENT = "GCNLLR_OBJECT_CACHE_SIZE"
DEFAULT_MAX_SIZE = "20G"
_SIZE = re.compile(r"^[1-9][0-9]*(\.[0-9]+)?[KMGT]i?$")
# Programs the GCC driver runs to produce an object.
_PROGRAMS = ("cc1", "cc1plus", "as")
# Variables the cache sets for each launch; CMake configure arguments name the
# launcher. Cached launcher variables that a later build without the option
# must clear, so that it behaves exactly as before.
CMAKE_VARIABLES = ("CMAKE_C_COMPILER_LAUNCHER", "CMAKE_CXX_COMPILER_LAUNCHER",
                   "GCNLLR_OBJECT_CACHE_LAUNCHER", "GCNLLR_OBJECT_CACHE_BASE_DIR")


class ObjectCacheError(RuntimeError):
    pass


def resolve(value=None, size=None, environ=None):
    """The requested cache ({"directory", "max_size"}) or None when not requested.
    The command line wins over GCNLLR_OBJECT_CACHE / GCNLLR_OBJECT_CACHE_SIZE."""
    environ = os.environ if environ is None else environ
    raw = str(value) if value is not None else environ.get(ENVIRONMENT, "")
    if not raw.strip():
        if size is not None:
            raise ObjectCacheError("--object-cache-size needs --object-cache")
        return None
    path = Path(raw).expanduser()
    if not path.is_absolute():
        raise ObjectCacheError(f"The object cache must be an absolute directory: {raw}")
    limit = str(size if size is not None else environ.get(SIZE_ENVIRONMENT) or DEFAULT_MAX_SIZE)
    if not _SIZE.match(limit):
        raise ObjectCacheError(f"Invalid object cache size {limit!r}; use e.g. 20G or 512M")
    return {"directory": path.resolve(), "max_size": limit}


def _program(driver, name, env):
    found = subprocess.run([driver, "-print-prog-name=" + name], capture_output=True, text=True,
                           env=env, check=True).stdout.strip()
    path = Path(found)
    if not path.is_absolute():
        resolved = shutil.which(found, path=env.get("PATH"))
        if not resolved:
            raise ObjectCacheError(f"Cannot locate {name} for {driver}")
        path = Path(resolved)
    return path


def compiler_identity(env):
    """Content identity of the C and C++ compilers the build selected."""
    digest = hashlib.sha256()
    for variable in ("CC", "CXX"):
        driver = shutil.which(env.get(variable, ""), path=env.get("PATH"))
        if not driver:
            raise ObjectCacheError(f"Cannot locate the {variable} compiler for the object cache")
        version = subprocess.run([driver, "--version"], capture_output=True, text=True, env=env,
                                 check=True).stdout
        digest.update(f"{variable}\0{version}\0".encode())
        for path in (Path(driver), *(_program(driver, name, env) for name in _PROGRAMS)):
            if path.is_file():
                digest.update(path.name.encode() + b"\0" + hashlib.sha256(path.read_bytes()).digest())
    return digest.hexdigest()


def require_launcher(env):
    """The ccache executable on the build PATH; the option is never silently ignored."""
    launcher = shutil.which("ccache", path=env.get("PATH"))
    if not launcher:
        raise ObjectCacheError("--object-cache needs ccache on the build PATH "
                               "(MSYS2: pacman -S mingw-w64-x86_64-ccache)")
    return launcher


def prepare(cache, env, work, stats_log):
    """Environment and CMake arguments for one cached build step.

    Returns (env, cmake_arguments, record). Raises when ccache is missing: the
    option is never silently ignored."""
    env = {name: value for name, value in env.items() if not name.upper().startswith("CCACHE_")}
    launcher = require_launcher(env)
    directory = Path(cache["directory"])
    directory.mkdir(parents=True, exist_ok=True)
    identity = compiler_identity(env)
    stats_log = Path(stats_log)
    stats_log.parent.mkdir(parents=True, exist_ok=True)
    stats_log.write_text("", encoding="utf-8")
    env.update(CCACHE_DIR=str(directory), CCACHE_MAXSIZE=cache["max_size"],
               CCACHE_COMPILERCHECK="string:" + identity, CCACHE_STATSLOG=str(stats_log))
    version = subprocess.run([launcher, "--version"], capture_output=True, text=True, env=env,
                             check=True).stdout.splitlines()[0].strip()
    launcher_path = Path(launcher).as_posix()
    arguments = ["-DCMAKE_C_COMPILER_LAUNCHER=" + launcher_path,
                 "-DCMAKE_CXX_COMPILER_LAUNCHER=" + launcher_path,
                 "-DGCNLLR_OBJECT_CACHE_LAUNCHER=" + launcher_path,
                 "-DGCNLLR_OBJECT_CACHE_BASE_DIR=" + Path(work).resolve().as_posix()]
    record = {"directory": str(directory), "max_size": cache["max_size"], "launcher": launcher_path,
              "version": version, "compiler_identity": identity, "stats_log": str(stats_log),
              "guest_base_dir": Path(work).resolve().as_posix()}
    return env, arguments, record


def cleared_arguments(cmake_cache):
    """Arguments that remove a previous build's launcher from an existing tree."""
    try:
        text = Path(cmake_cache).read_text(encoding="utf-8", errors="replace")
    except OSError:
        return []
    configured = {line.split(":", 1)[0] for line in text.splitlines()
                  if ":" in line and "=" in line and line.split("=", 1)[1].strip()}
    if not configured.intersection(CMAKE_VARIABLES):
        return []
    return ["-D" + name + "=" for name in CMAKE_VARIABLES]


def _group(path):
    text = path.replace("\\", "/")
    if "/generated/chunks/" in text:
        return "firmware_chunks"
    if "function-native/" in text:
        return "function_native"
    return "other"


def summary(stats_log):
    """Per-build results from the ccache stats log: one block per compiler call."""
    totals = {"calls": 0, "hits": 0, "direct_hits": 0, "preprocessed_hits": 0, "misses": 0,
              "uncacheable": {}}
    groups = {}
    current = None

    def finish(block):
        if block is None:
            return
        path, counters = block
        totals["calls"] += 1
        group = groups.setdefault(_group(path), {"calls": 0, "hits": 0, "misses": 0, "uncacheable": 0})
        group["calls"] += 1
        if "direct_cache_hit" in counters or "preprocessed_cache_hit" in counters:
            totals["hits"] += 1
            group["hits"] += 1
            totals["direct_hits" if "direct_cache_hit" in counters else "preprocessed_hits"] += 1
        elif "cache_miss" in counters:
            totals["misses"] += 1
            group["misses"] += 1
        else:
            group["uncacheable"] += 1
            for name in counters or ["unclassified"]:
                totals["uncacheable"][name] = totals["uncacheable"].get(name, 0) + 1
    try:
        lines = Path(stats_log).read_text(encoding="utf-8", errors="replace").splitlines()
    except OSError as error:
        raise ObjectCacheError(f"Cannot read the object cache stats log: {error}") from error
    for line in lines:
        line = line.strip()
        if not line:
            continue
        if line.startswith("#"):
            finish(current)
            current = (line[1:].strip(), [])
        elif current is not None:
            current[1].append(line)
    finish(current)
    totals["groups"] = groups
    return totals
