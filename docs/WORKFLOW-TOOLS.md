# Preparation tools

`tools/workflow_support.py` provides correlated GameCube debug requests,
receipt and runtime-library verification, isolated sessions with preserved
memory cards, validated original ISO/GCM boot regions, and exact donor-lock
dependency preparation. Title profiles, REL/PAK readers, graphics caches,
controller routes and product payloads remain with their consumers.

Consumers can pin a separate `gcnllr-tools` submodule to use these helpers
without changing their runtime pin. Pass the runtime checkout to
`prepare_dependency(engine, work, dependency_id)`; the helper resolves that
checkout's pinned donor lock and reuses only an exact clean dependency. Set
`acquire=False` to require an existing offline checkout. Original disc images
are opened for reading only. Existing different extracted data is rejected.
Compressed-image conversion remains with the existing donor image pipeline.

`tools/debug_transport.py` is an MIT-licensed newline transport. Its
`JsonLineClient` takes caller-owned `encode` and `validate` functions and an
explicit `max_response`; command encoding, response IDs and size policy stay
with the protocol adapter. A failed read closes the connection without
retrying a potentially mutating command or terminating the runtime.

`tools/artifact_closure.py` retains wiillr's PE import/export and forwarder
checks, ELF dependency relocation and Mach-O dependency/signing checks.
This module is GPL-3.0-or-later; its license is
`licenses/wiillr-tools-COPYING`. It is independent of the MIT transport and
receipt/session helpers. Consumers distributing that module must retain its
license and corresponding source obligations.

The synthetic contracts in `tests/test_workflow_support.py` and
`tests/test_shared_transport_artifacts.py` require no game data. They verify
fragmented and malformed replies, pending-request timeout behavior, artifact
mutation and dependency closure, disc bounds, card preservation and pinned
dependency acquisition/reuse.

`tools/pipeline_cache.py` builds a title's bundled initial pipeline cache. A
title declares it as `application.pipeline_cache` (a path in the title
repository). The packager validates it, ships it as
`runtime/bin/initial_pipeline_cache.db` and records its SHA-256, size and row
counts under `pipeline_cache` in `PACKAGE-RECEIPT.json`. Play copies the
shipped seed into a profile cache named for its hash (in a source checkout
it uses the declared file), so Aurora compiles the listed pipelines in the
background at start. `merge OUTPUT INPUT...` unions session
`display-cache/.../pipeline_cache.db` files by key. It keeps the earliest first
frame and writes a rollback-journal database in a fixed row order. It refuses
another cache schema, malformed rows, conflicting keys and mixed
configuration versions unless `--drop-older-config-versions` is given.
`inspect` validates one cache and prints its counts. Rows hold render-state
and shader-selection records only: no driver binaries, paths or game data.
The Dawn `dawn_cache.db` beside it holds compiled driver code for one GPU and
driver, and is never shipped.

## Shared object cache

`tools/title.py build --object-cache DIR` (or `GCNLLR_OBJECT_CACHE=DIR`) routes
every C/C++ compile of the native application, its firmware static library
and the launcher through ccache with one cache directory that other work
roots and builds share. `--object-cache-size` / `GCNLLR_OBJECT_CACHE_SIZE`
bound it (default 20G; ccache evicts the oldest objects). The bound is also
written to the cache directory's own `ccache.conf`, so `ccache -s` on that
directory and builds that open it without the option apply the same limit; no
user or system ccache configuration is touched. The command line
wins over the environment. `tools/recompcore_build.py` accepts the same
options; the block-native producer receives them through the environment.
Without the option nothing changes: no compiler launcher, no ccache settings,
and a tree that was configured with a cache is reconfigured without it. A
requested cache with no `ccache` on the build PATH fails before generation.

Exactness. ccache reuses an object only for the same preprocessed input,
arguments and compiler. The compiler check is a hash of the gcc/g++ drivers,
`cc1`, `cc1plus` and `as` contents plus their version text, so a rebuilt
compiler at the same path never hits. It names the compilers the build tree
actually uses: those an existing tree's `CMakeCache.txt` records, or for a new
tree those passed to configure. When an existing tree's compilers differ from
the toolchain the build would configure now (for example after a PATH change),
the build fails rather than filing one compiler's objects under the other's
identity; restore the toolchain or remove the tree. Inherited `CCACHE_*` settings are
removed, and the build environment pins `CCACHE_SLOPPINESS=`, `CCACHE_BASEDIR=`,
`CCACHE_HASHDIR=1`, `CCACHE_IGNOREOPTIONS=` and `CCACHE_IGNOREHEADERS=`, which
outrank a shared cache directory's or the system's `ccache.conf` (the guest
targets' launcher `base_dir=` argument still outranks them). So ccache's strict defaults apply: the current date joins the hash
of a `__DATE__` user, and `__TIME__` users and precompiled headers are compiled
every time rather than reused.

Paths. ccache can make paths relative only under one base directory on one
drive. The generated guest targets (`gcnllr_native_firmware` and
`gcnllr_native_apploader`, the BIOS and apploader chunks, and
`gcnllr-native-reset`, the function-native DOL units and the REL catalog) use `base_dir=<work root>`: their work-root sources and headers use
no `__FILE__`, and GCC writes only the source basename into the object, so the
relative compile is byte-identical to the plain one. Every other target keeps
absolute paths, so `__FILE__` strings in dependencies (Abseil, Dawn, Tracy,
GXRuntime graphics) stay exactly what an uncached build produces; those
objects hit only when the same work root rebuilds them. Sources outside the
work root (the clone, the shared `--cache` firmware chunks) stay absolute, so
cross-work-root reuse needs the same clone and `--cache` paths.

What hits across work roots. A direct (command-line) lookup misses when a
target's definitions differ, but ccache then hashes the preprocessed source,
which excludes `-D`/`-I` options. Measured on Melee: a default build after a
`gx_frame_packets=false` build in another work root hit all 844 DOL units and
the 93 BIOS chunks from the preprocessed hash; renderer and engine sources whose
preprocessed text differs between modes, and dependency sources under the work
root (absolute paths), compiled again. Debug (`--quality quick`) compiles use
`-g`, which hashes the build directory, so they reuse only within a work root.

Each build writes its own stats log (`recompcore-system/logs/ccache-stats.log`,
`logs/launcher-ccache-stats.log`); hit, miss and uncacheable counts, split
into firmware chunks, function-native units and other sources, go into
`recompcore-system/native-build.json` (`object_cache`) and the title receipt
(`object_cache.used`, `.native`, `.launcher`). Keep the directory off the
system drive and off slow shared disks; any drive the build can reach works.
