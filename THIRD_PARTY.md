# Licensing and provenance

`tools/native_graphics.py` (GPL-3.0-or-later) adapts BlueWake
`scripts/windows/native_gx_gen.py`, `cmake/composite/native_gx_run.h` and
`native_gx.c` at `99ac007bd73477aa617f237c695cc27759135d9f`. It uses the pinned
CPU instruction lowering with title-owned operation metadata, guarded memory
ownership, callback-free speculative execution and actual FIFO-capacity
admission. The shared adapter contains no Wind Waker address table. Generated
operation bodies and copied kernel/runtime files remain private build outputs;
their source/plan/output identities are recorded. The donor GPL license is
preserved in `third_party/bluewake/LICENSE`. Original bodies remain a separate
build-time choice. This does not relicense the framework's original MIT glue,
nor grant rights to firmware, game data or generated guest instructions.

`tools/firmware_direct_calls.py` and its generated runtime adapt the generic
call/return preparation from BlueWake `scripts/windows/direct_calls.py` and
`cmake/composite/direct_calls.h` at
`99ac007bd73477aa617f237c695cc27759135d9f` (GPL-3.0-or-later).
The adapter derives actual firmware ranges, uses the existing machine boundary
predicate and statically names its generated functions. It does not use the
upstream Wind Waker native-address tables, eligibility ranges or watch-list
scanner. Original dispatch remains selectable. Inputs/outputs and source hashes
are retained privately in CPU build receipts; no firmware bytes are committed.


`tools/firmware_blocks.py` adapts the native block preparation in BlueWake
`scripts/windows/fast_blocks.py` at
`99ac007bd73477aa617f237c695cc27759135d9f` (GPL-3.0-or-later).
It reuses that pinned parser and label construction, with a GPL-marked
PC-preserving refund-copy builder. The `prepared` mode retains every PC store;
`lean` uses the pinned donor's observation/exit-PC copies. `lean-memory` also
uses that commit's `lean_memory.py` and `lean_deadlines.py` to omit redundant
RAM-only PC/suffix stores and deadline tests. The guarded gather header keeps
GPU-owned RAM, aliases, journals and reservations on their observing paths.
These three retain the original instruction path after a deadline refund.
The separately selectable `behaviour` candidate also adapts that pin's
`behaviour_timing.py` and `return_ranges.py` for block-boundary event delivery
and native return dispatch; precise timing remains a build-time choice.
These passes use no
title-specific reserved addresses. The build records the original firmware
source receipt, parser/helper/generator hashes and every derived source hash.
Original and prepared private firmware outputs stay separate; no firmware or
generated guest code is committed. This does not relicense the donor or other
original MIT files.

`tools/firmware_native_gx.py` (GPL-3.0-or-later) adapts the same BlueWake pin's
`native_gx_gen.py`, `native_gx_run.h`, `native_replay.h` and `inline_fp.h`.
Its build-time `native-gx` firmware provider uses verified BIOS function
ranges and the BIOS chunk layout, without importing Wind Waker addresses.
It compiles whole functions onto local registers and batches their FIFO
bytes, retaining observed RAM access, undo on conservative rejection and
the original AOT implementation. Private generated files preserve GPL
provenance and stay outside the checkout. Input and output identities are
included in the build receipt. This candidate requires native contract and
real BIOS validation; generation alone establishes no correctness or speed.

The FIFO translation handoff design in `src/native_services/fifo_worker.hpp`
is adapted from RecompCore `GXRuntime/backends/aurora/aurora_graphics.cpp`
at `338a3dbcdd384142f0fe40db44e0cd1d1b0c61e4` (GPL-3.0-or-later).
It retains donor buffer-capacity reuse, parse-outside-lock and drain/join
ownership, with ordered machine-thread callbacks replacing donor direct
device effects. Its GPL license is preserved; this does not relicense other
original MIT sources. The existing donor license notices remain in place.
The native GX service also adapts that donor's recording-ownership design for
an experimental completed-XFB VI policy. Ordered machine callbacks release
recording ownership before waiting for the owner and restore it on failure.
`adapt_window.cmake` keeps donor GXCore copy resources behind actual-copy-byte
and layout validation; generated adapted donor files retain their GPL notices.
`src/native_services/texture_readback.cpp` adapts the same pinned Aurora
`lib/gfx/texture.cpp` readback implementation (GPL-3.0-or-later), retaining
ordered actual RGBA bytes with worker-owned staging and completion events.

`src/recompcore/guest_memory_dirty.c` adapts the same pinned donor's
`GXRuntime/src/guest_memory_dirty.c` (GPL-3.0-or-later), preserving separate
cache-flush/device-write and actual-write generations with atomic publication
for the cooperating native CPU and graphics threads.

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

## Native CPU and machine integration

`src/recompcore/module.c` adapts fixed CPU/MEM1 ownership checks from pinned
BlueWake `cmake/composite/module_cpu_contract.h` and consumes RecompCore's
GPL-2.0-or-later `StaticRecompABI.h`. It uses the native module's cooperating
execution loop; original licenses remain applicable. `firmware.c` reuses
BlueWake `runtime/host/src/ipl_sram.c` defaults as actual EXI device data.
Privileged-operation source transformations do not relicense donor code.
Original generated chunks and adaptation receipts remain private build inputs.

The native machine's direct-call approval also adapts BlueWake's pinned
`cmake/composite/direct_calls.h`, `direct_skip.h` and `dispatch_loop.h` protocol.
SDK provider handshakes reuse its `native_math.c`, `native_vec.c`,
`native_j3d.c` and `native_skin.c`; the optional title module geometry group
uses `native_game_math.c`. Their existing licenses and attribution remain in
the pinned checkout and module build. Whole-code verification, invalidation
and host-provider binding are integration work; they do not relicense those
implementations. The mixed native machine uses the maintained Dolphin-derived
`third_party/lle/runtime/src/si.c` device with its original GPL notice,
independent of that runtime's CPU representation.

The optional native-title integration additionally adapts BlueWake's composite
preparation passes and SDK/vector/J3D/search kernels at the locked BlueWake
revision. Numeric operations and conversion helpers come from the same pinned
GXRuntime/RecompCore dependency used by the graphics service, with DolRecomp
`b8b534591cba8ca7cd43943a655ee6e2591cf5de`. These remain GPL components with
their original notices. The title generator retains the GXRuntime and BlueWake
licenses with private output and records source and generated-file hashes.
Original canonical-state/bus/interrupt adapters do not relicense those sources.
See [the integration notes](docs/NATIVE-TITLE.md) for qualification limits.

`tools/native_memory.py` emits native memory wrappers whose deferred PC/timing
observation structure adapts `BW_ACCESS_AT` / `BW_ACCESS_ATO` from the pinned
BlueWake `cmake/composite/gather_pipe.h`. Generated wrappers carry GPL-3.0-or-later
notices. The generator retains the maintained machine bus for observed or
nonordinary accesses and preserves native-code dirtiness. The generator itself
is original MIT code; this does not relicense adapted generated components.

`tools/native_memory_ownership.py` generates private overlays of pinned
RecompCore `GXRuntime/include/core/cpu.h` and BlueWake composite
`gather_pipe.h` / `inline_gpr.h`. Their original GPL-covered semantics and
notices remain applicable. The overlay receipt pins exact donor header hashes
and records common adapter and output identities. Original memory ownership,
page-barrier interfaces and lifetime management are MIT; they do not relicense
the adapted donor headers or guest-derived chunks.

`src/software_gx/prepare.py` privately adapts the maintained GPL-3.0-or-later
software floor in `third_party/lle/runtime/src/gx.c`, `gx_raster.c` and
`include/gx/gx_raster.h`, verifying exact input hashes before generation. The
extracted vertex sizing, scalar raster arithmetic and derived copy adapter
retain GPL notices. New portable device/platform and presentation bindings
do not relicense that renderer. The standalone provider has no legacy CPU
executor or title startup data; integrated boot qualification remains separate.

`src/firmware_services/texture_sampler.c` adapts sampler field computation from
pinned Aurora `GXTexture.cpp` (`GXInitTexObjLOD`), copyright (c)2022 Luke Street,
MIT. It retains that attribution; Aurora's MIT license is preserved with the
dependency. The surrounding firmware code-identity, guest ABI, ownership and
timing adapters are original gcnllr code. It does not import a title's addresses
or data. Original native instruction bodies remain a build-time alternative.

## Research-only sources

`src/native_services/retail_copy.hpp` adapts the copy-trigger format mapping
from pinned RecompCore `338a3dbc` `graphics/frontend/src/retail_gx_frontend.cpp`,
with the existing gcnllr Z16 alias and intensity-control corrections. It retains
GPL-3.0-or-later licensing. Useful GPU copy kernels remain donor-derived; the
first-class Aurora renderer does not reinstate the old packet/state frontend.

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
