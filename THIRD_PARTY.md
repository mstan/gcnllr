# Licensing and provenance

The root MIT license applies to new original gcnllr files, not imported work.
No MIT-only combined-executable claim is made. GPL-containing reference and
native builds retain applicable GPL terms and notices.

## LLE reference snapshot

`third_party/lle` contains only tracked source from `mstan/gcnlle` commit
`7587800726afe815ceaca0e75c50fc66a783a8b4`. Imported paths are enumerated in
`donors.lock.json`. It includes the corrected project-specific DolRecomp
compiler, device implementations, software/Vulkan renderer, DSP core and
tests. Original license headers, LICENSE, THIRD_PARTY_NOTICES.md and nested
UPSTREAM.md files are retained. In particular:

- DolRecomp and project runtime: GPL-3.0 family, as marked in their sources.
- Dolphin DSP and adapted renderer/device work: component notices retained;
  Dolphin DSP is GPL-2.0-or-later.
- Segher Boessenkool's IPL descrambler: GPL-2.0-or-later.
- ModernGekko/RecompCore-derived module activation: upstream provenance retained.

Local changes are isolated and documented by Git: external generated-source
directory, build/host portability integration and gcnllr-facing diagnostics.
The old shell generation scripts are historical imported source, not the
supported bootstrap workflow. Use tools/reference_build.py.

## Aurora

`third_party/aurora` is the upstream MIT renderer/service foundation at the
exact commit in donors.lock.json. It is distinct from the modified Aurora
inside the comparison donor's RecompCore checkout. Its own license and
transitive dependency notices remain in that submodule.

`src/aurora/adapt_window.cmake` makes bounded adaptations to two pinned source
files in the build directory, leaving the submodule intact. Hidden automated
rendering continues when explicitly requested, paused event waits are bounded,
and owning GX WebGPU objects are released before DLL/static destruction. Those
adapted translation units remain Aurora-derived MIT code, with upstream notices.
The native display currently qualifies Vulkan on Windows; other native host
backends and platforms require their own live checks.

## Wind Waker comparison donor

`third_party/bluewake` is an exact Git submodule at the commit recorded in
`donors.lock.json`. Its GPL license, RIGHTS_AND_LICENSES.md and dependency lock
remain authoritative for that imported work. The native adapter fetches the
actual pinned RecompCore and DolRecomp commits into the selected work root.
The runtime includes Aurora/MIT, Dolphin-derived/GPL components and other
dependencies with their own notices. Preserve those notices in any future
distribution; no release archive is produced by this repository bootstrap.

Original author identities remain in donor Git history and source notices.
The native adapter uses existing builder APIs to redirect storage and select
the local baseline; it does not relabel donor implementation bodies as MIT.

## Research-only sources

docs/DONORS.md distinguishes candidates from incorporated code. No SA2B,
Luigi's Mansion, lunchbox, Pureikyubu or other research-only implementation is
vendored by this initial integration. No inference of reuse rights follows
from public visibility alone. New imports require an exact revision, file
inventory and retained applicable license/copyright notices.

## Private inputs and output

Console IPL/DSP ROMs, discs, extracted executables, translated guest source,
compiled game modules, save files, snapshots and capture imagery stay local.
The owner supplies them. A translator's license does not itself license the
game-derived output for distribution.
