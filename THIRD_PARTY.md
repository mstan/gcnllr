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

The new portable DSP AOT engine and offline compiler specialize the vendored
Dolphin DSP semantic operators; they do not import a JIT emitter. New engine,
generator and synthetic fixtures are MIT, while modified DSP semantic/core
files retain their original GPL notices. Generated private catalogs and all
firmware-derived words remain outside source control. The combined binary
retains the DSP's applicable GPL terms. See docs/DSP-AOT.md.

`src/native_dsp` adapts the maintained Dolphin DSP host/device and the pinned
BlueWake HLE adapter behind one build-selected C ABI; these bridge files retain
GPL-3.0-or-later notices. Its build derives a bounded ROM-service correction in
the build directory, preserving the pinned source's GPL notice and checkout.
The corrected official-ROM echo is covered by actual IROM AOT and development
interpreter comparisons. The maintained DSP hardware interface now implements
IRAM-out through its existing host DMA contract and rejects invalid local
transfers without process termination; original copyright/license headers stay.

`src/native_audio` ports the maintained AI model and pinned RecompCore
`Source/Core/Core/HW/DSP.cpp` ARAM/register/completion behavior into a common
device service. It reuses BlueWake's stereo conversion and GXRuntime AID/PCM
primitive. It retains GPL-3.0-or-later notices, distinct from the MIT standalone
AOT generator/engine above. Hardware timings, register masks and HSP None
behavior come from that pinned source; they are not title accelerators.
No ROM or uploaded microcode words are included in these source files/tests.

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

The integrated `machine-native` service uses that same pinned RecompCore graph,
without the BlueWake executable, CPU runtime or title startup. Adaptations in
`src/native_services/adapt_window.cmake` generate copies of Aurora's window,
WebGPU loader, GX shutdown, pipeline cache and GXCore draw translation units,
and the GPL retail frontend. Original implementation licenses still apply to
those adapted files. Changes provide DLL lifecycle/runtime loading, ordered
hardware effects, first-use pipeline fallback, strict display-list errors and
machine-visible texture readback. New C ABI glue and tile encoder are original
code. The combined library includes GPL components; its fixed donor pin and
binary hash are recorded under the private work root. Nothing here changes
the redistribution terms of the donor or its dependencies.

The GXCore adaptation now permits its existing topology-preserving batching
for direct vertices with unchanged state/XF identity. Its GPL source/license
remains intact. Guest-visible memory/copy ordering is unchanged.

`src/cpu/ipl_math.c` adapts the portable 3x4 matrix operations in
`GXRuntime/graphics/aurora/lib/dolphin/mtx/mtx.c` at the same pinned RecompCore
revision. Aurora is MIT, Copyright (c) 2022 Luke Street; its retained LICENSE
applies to this arithmetic adaptation. Firmware binding hashes, guest ABI
guards and service integration are new code. No firmware body is embedded.

`src/cpu/ipl_gx.c` adapts the TEV order field packing in the same Aurora
revision's `lib/dolphin/gx/GXTev.cpp` (`GXSetTevOrder`), under the same MIT
license and Luke Street copyright. It adds original guest ABI validation,
live firmware binding and actual memory/gather-pipe effects. The GPU YUY2
encode/decode shaders in `src/native_services/gpu_bridge.cpp` are original
MIT code, using the existing integer conversion contract.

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
