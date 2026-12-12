# SPDX-License-Identifier: MIT
"""Opt-in shared compiled-object cache for title builds.

`title.py build --object-cache DIR` (or GCNLLR_OBJECT_CACHE) routes every C/C++
compile of the native application, its firmware library and the launcher
through ccache with one cache directory that several work roots and clones may
share. Without the option nothing changes: no launcher, no ccache variables.

Exactness rules:
- The compiler identity is the content of the drivers and the internal
  programs they run (cc1, cc1plus, as) plus their version text, not mtimes,
  for the compilers the build tree uses: an existing tree's CMakeCache.txt
  compilers, which must match the current toolchain, else the new tree's.
- The size bound is also written to the cache directory's own ccache.conf.
- Generated guest code (the firmware and apploader chunk libraries and the
  function-native executable sources) is hashed with CCACHE_BASEDIR set to the work root, so
  work-root paths become relative and other work roots hit. Those units use no
  __FILE__/__DATE__/__TIME__, and GCC writes only the source basename into a
  COFF object, so a relative compile is byte-identical to an absolute one.
- Every other target keeps absolute paths: their __FILE__ strings and debug
  paths are exactly what an uncached build produces. They still go through the
  cache, which hits when the same work root rebuilds them.
- ccache's own temporal-macro and compiler-option checks stay at their strict
  defaults; inherited CCACHE_* settings are removed. ccache still reads the
  cache directory's ccache.conf and the system configuration, which a shared
  cache may carry; STRICT_ENVIRONMENT pins every setting that could loosen
  hashing (environment outranks both files). The guest targets' command-line
  base_dir=<work root> outranks the environment and still applies.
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
# Settings a pre-existing ccache.conf (shared cache directory or system) could
# use to loosen hashing, pinned to ccache's strict defaults in the build
# environment: no sloppiness, no base_dir (absolute paths), the working
# directory hashed with debug info, no ignored options or manifest headers.
STRICT_ENVIRONMENT = {"CCACHE_SLOPPINESS": "", "CCACHE_BASEDIR": "", "CCACHE_HASHDIR": "1",
                      "CCACHE_IGNOREOPTIONS": "", "CCACHE_IGNOREHEADERS": ""}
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


# CMake cache entries naming the compilers a configured tree uses.
_CMAKE_COMPILERS = (("CC", "CMAKE_C_COMPILER", "cc"), ("CXX", "CMAKE_CXX_COMPILER", "c++"))


def _cmake_cache_entry(text, name):
    for line in text.splitlines():
        key, separator, value = line.partition("=")
        if separator and key.split(":", 1)[0] == name:
            return value.strip()
    return None


def _same_file(first, second):
    return os.path.normcase(os.path.realpath(first)) == os.path.normcase(os.path.realpath(second))


def tree_compilers(env, cmake_cache=None):
    """The C and C++ compilers a build tree will actually use.

    A new tree (no CMakeCache.txt) uses what configure receives now: CC/CXX,
    else cc/c++, on the build PATH. An existing tree keeps the compilers its
    CMakeCache.txt records; when those differ from the toolchain the caller
    would configure now, this fails rather than storing one compiler's objects
    under the other's identity."""
    current = {}
    for variable, _, default in _CMAKE_COMPILERS:
        name = env.get(variable) or default
        found = shutil.which(name, path=env.get("PATH"))
        if not found:
            raise ObjectCacheError(f"Cannot locate the {variable} compiler ({name}) for the object cache")
        current[variable] = Path(found)
    cmake_cache = Path(cmake_cache) if cmake_cache is not None else None
    if cmake_cache is None or not cmake_cache.is_file():
        return current
    text = cmake_cache.read_text(encoding="utf-8", errors="replace")
    used = {}
    for variable, entry, _ in _CMAKE_COMPILERS:
        recorded = _cmake_cache_entry(text, entry)
        if not recorded:
            # Configure stopped before choosing; the next one uses the current toolchain.
            used[variable] = current[variable]
            continue
        path = Path(recorded)
        if not path.is_absolute():
            path = Path(shutil.which(recorded, path=env.get("PATH")) or recorded)
        if not path.is_file() or not _same_file(path, current[variable]):
            raise ObjectCacheError(
                f"{cmake_cache.parent} was configured with {entry}={recorded}, but this build's toolchain "
                f"resolves {variable} to {current[variable]}. The object cache would file one compiler's "
                "objects under the other's identity; restore that toolchain on PATH or remove the build tree.")
        used[variable] = path
    return used


def compiler_identity(env, compilers=None):
    """Content identity of the C and C++ compilers the build tree uses
    (tree_compilers; a new tree's compilers when not given)."""
    compilers = compilers or tree_compilers(env)
    digest = hashlib.sha256()
    for variable in ("CC", "CXX"):
        driver = str(compilers[variable])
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


def write_cache_limit(launcher, directory, max_size, env):
    """Record the size bound in the cache directory's own ccache.conf, so
    `ccache -s` on that directory and builds that open it without the option
    apply the same limit. Only that file is written, never a user or system
    ccache configuration."""
    config = Path(directory) / "ccache.conf"
    scoped = {name: value for name, value in env.items() if not name.upper().startswith("CCACHE_")}
    scoped.update(CCACHE_DIR=str(directory), CCACHE_CONFIGPATH=str(config))
    try:
        subprocess.run([launcher, "--set-config", "max_size=" + max_size], capture_output=True, text=True,
                       env=scoped, check=True)
    except subprocess.CalledProcessError as error:
        raise ObjectCacheError(f"Cannot record the object cache size {max_size} in {config}: "
                               f"{(error.stderr or error.stdout or '').strip()}") from error
    return config


def prepare(cache, env, work, stats_log, cmake_cache=None):
    """Environment and CMake arguments for one cached build step.

    cmake_cache is the build tree's CMakeCache.txt: an existing tree's recorded
    compilers define the compiler identity (tree_compilers). Returns (env,
    cmake_arguments, record). Raises when ccache is missing: the option is never
    silently ignored."""
    env = {name: value for name, value in env.items() if not name.upper().startswith("CCACHE_")}
    launcher = require_launcher(env)
    directory = Path(cache["directory"])
    directory.mkdir(parents=True, exist_ok=True)
    compilers = tree_compilers(env, cmake_cache)
    identity = compiler_identity(env, compilers)
    config = write_cache_limit(launcher, directory, cache["max_size"], env)
    stats_log = Path(stats_log)
    stats_log.parent.mkdir(parents=True, exist_ok=True)
    stats_log.write_text("", encoding="utf-8")
    env.update(STRICT_ENVIRONMENT)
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
              "compilers": {variable: Path(path).as_posix() for variable, path in compilers.items()},
              "config": config.as_posix(), "strict_environment": dict(STRICT_ENVIRONMENT),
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
