# BIOS implementation and validation

The BIOS gate is real reset/IPL boot and pristine sustained operation. The
owner deferred the remaining timing/audio follow-up on 2026-10-24 to proceed
with Wind Waker separately. BIOS runs omit the disc; no game executable,
donor startup state or captured machine state initializes the machine.

## Selected implementations

`GCNLLR_HOST=REFERENCE` (or `AURORA` for native display/input) retains the LLE
GX renderer and original compiled firmware wait loop. `NATIVE` selects the
adapted retail GX frontend/GXCore/Aurora service and the native IPL event wait.
Both execute the real reset, BS1 DMA and BS2 firmware. The CPU compiler and
these APIs are replaceable. There is no live backend handoff requirement.

Development CPU builds use native-first interpreter fallback with content-based
miss journals and captured pages. After fixing misses, qualify the route with
the separate `build/run --strict` artifact. Enabling fallback does not fix the
currently measured card-screen slowdown: that route already has zero CPU misses.
Machine-native builds select static DSP AOT by default. `--dsp lle` selects
the functioning DSP interpreter floor; other profiles keep their existing
defaults. See
[DSP-AOT.md](DSP-AOT.md) for offline generation, strict execution counters,
real BIOS frame/PCM comparisons and remaining qualification.

The DSP AOT compiler specializes the supplied ROM and observed uploaded
microcode offline, reusing the pinned Dolphin instruction semantics. Runtime
binding checks actual code identity. Strict AOT reports native instruction
counts and rejects an unresolved image before interpreter execution. It does
not use Dolphin's x64 JIT or generate executable code at runtime. AOT and the
interpreter share the real DSP/device interface; this execution choice is
separate from an HLE audio service. Native execution and exact PCM comparisons
alone do not establish sustained real-time delivery.

Every composed machine build uses instruction-derived CPU timing, including
the LLE providers. Uniform timing
is not accepted as evidence of hardware-speed firmware simulation: its fixed
block charge can advance video time before equivalent CPU work finishes.

## Native event wait

The supported operation is the actual IPL event-word wait at `0x813388DC`:
load a MEM1 word through r13, compare against zero, branch back while zero.
The implementation verifies the three live instructions, interrupt enable,
ordinary aligned MEM1 addressing, no pending exception and the actual word.
Outside that scope it leaves CPU state unchanged and ordinary native execution
continues. It does not substitute a successful event or change guest memory.

A successful idle slice leaves the wait PC and the same register/CR results as
the original loop and advances 6,144 core cycles. The dispatcher advances real
devices, time base and decrementer by those cycles. Actual interrupt delivery
and the firmware handler must change the event word before the caller can
leave its wait. The slice bounds added observation latency to 12.65 us at the
486 MHz core clock, below one VI halfline. This timing approximation belongs
to HLE; the LLE build executes every loop iteration.

`native_ipl_wait_contract` compares against instruction execution of the actual
loop and checks changed-code, nonzero-event and interrupts-disabled rejection.
Interpreter use in this isolated test is an oracle; accepted application runs
must report zero interpreter instructions and unresolved native misses.

## Rendering and delivery

The firmware provider also replaces repeated text work. The guarded encoding
getter and glyph mapper read the live font configuration and lookup tables;
Latin and supported Shift-JIS paths return the actual glyph index. The quad
continuation assembles all four actual vertices and colors into 56 FIFO bytes,
submits whole words through the real gather pipe, then restores the original
stack continuation and nonvolatile registers. This removes component-level bus
helpers and guest stack spills. It does not cache or substitute a rendered
text image. Unsupported inputs or any changed instruction byte retain original
static execution. Private instruction oracles pass 2,240 glyph cases, 16
encoding getters and 1,024 exact FIFO/ABI/continuation quad cases.

Latin layout has a wider native boundary: it reads current style, font geometry
and glyph widths, then returns the measured height, line widths and optional
line count. It supports explicit newlines, wrapping, truncation and character/
line limits, including the64-line early-zero result. SJIS, input/output aliases
and unsupported arithmetic retain original native execution. Its internal cycle
charge is an operation estimate. Caller
outputs and preserved registers are checked independently of that estimate.
The private oracle covers512 exact layout output/ABI cases, with at most99
guest cycles of estimation difference in those cases.
Another4,100 multiline/wrapped/line-cap cases match exact outputs, flags and
caller ABI; the largest timing-estimate difference there is2,640 cycles(5.4us).

Cached font-page placement computes the actual glyph rectangle and atlas
coordinates in native integer arithmetic, preserves the real stack spills and
continues into the original texture-load/draw path. Page changes still execute
the original initialization. Its2,048 firmware-oracle cases match geometry,
stack, flags and393-cycle charge exactly; every bound instruction byte is
mutation-tested.

Native `GXLoadTexObj` owns the checked default-region callback, non-CI texture
setup and its GXData/FIFO effects. Custom callbacks and CI paths retain original
execution. Native SU setup batches the supported indirect/TEV texture-coordinate
scales, preserving GXData, ordered BP commands and caller state. Each passes
2,048 actual-firmware oracle cases with exact cycles, flags, FIFO and memory
results. Live-byte guards include the called helpers; all guarded instruction
bytes are mutation-tested. `--lle firmware` selects the original compiled
routines for all these operations while retaining the chosen graphics provider.
Native `GXBegin` also batches the common clean/SU-only dirty-state path. Other
dirty groups retain original execution. Another2,048 firmware-oracle cases
match GXData, FIFO, caller ABI, flags and cycles exactly, including zero-count
draw starts. No primitive is discarded by the replacement.

The native build also substitutes verified SDK matrix copy and concatenation
entries with portable host operations adapted from Aurora. The caller contract
is aligned ordinary MEM1 3x4 floats with finite normal/zero components of
magnitude at most 65,536, GQR0 float loads/stores and the ordinary FP mode.
Identical input/output matrix aliases are supported. Partial overlaps retain
the original routine's memory access order. All ranges also fit the actual
CPU RAM allocation, including the uncached MEM1 alias.
It preserves nonvolatile EABI registers, LR/SP, output layout and reservation/
native-code invalidation effects; scratch registers and dead stack contents
are not an API. Unsupported inputs continue through the original compiled
routine. Selection remains at build time; the reference executes that routine.
The first binding checks the function hash; every later entry compares all
live instruction bytes to that verified private copy. Raw stores cannot evade
the check. The concatenation constant pair is checked on every entry.
Matrix copy is exact for eligible values; concatenation permits normal float
rounding differences. The optional private-fixture matrix test executes the
actual supplied firmware in an isolated instruction oracle: 4,000 copy/concat
and in-place cases pass, maximum absolute difference 0.0000191 for tested
components in [-10,10]. This is bounded evidence, not every float case.

The IPL rotation/translation routine at `0x813074CC` has a native counterpart
in the same firmware group. It uses the actual live quantized sine/cosine
tables, the original single-precision operation order and supplied translation.
Ordinary EABI stack/MEM1 buffers, round-to-nearest mode with FP traps disabled,
normal/zero table values of magnitude at most one (nonzero values at least
2^-32) and translations rounding to normal/zero floats through 65,536 are
eligible. Translation arguments need not already be single precision: the
firmware uses them only in single-precision stores. Other cases keep the
original static instructions. Both the
routine and its two table-lookup helpers have live-byte identity guards.
The private firmware oracle checks 8,000 varied table/angle/translation cases
with exact matrix bytes and retired-cycle cost, plus every instruction byte's
mutation rejection. Host trigonometry and host frame interpolation are not used.

The same group includes rotation without translation, in-place basis scaling,
3x3 inverse-transpose, three-source RGBA blending and vector Hermite animation
curves. The curve implementation evaluates the firmware's actual time,
endpoints and tangents in its single-precision dependency order, reusing the
same coefficients across three channels. It preserves endpoint clamps and
supported output aliases. This is guest animation work, not host frame
interpolation. Each binds all live
routine/helper bytes and validates ordinary MEM1 buffers and supported FP
controls before changing state. Inverse-transpose preserves the original
singular result; unsupported near-singular or exceptional arithmetic remains
with the original compiled firmware. RGBA blending reads live channels and
weights and preserves the original channel order, including supported aliases.
The private oracle checks 2,000 cases per operation with exact tested output
bytes, caller ABI and cycle charges, plus changed-code and unsupported-input
rejection. This is bounded caller-contract evidence.

Native text/GX services can submit a validated byte buffer through the existing
gather pipe in one host call. Every 32-byte burst still uses the original FIFO
publication, wrapping, RAM writes and CP effects. Ownership includes the exact
CPU and bus callback identity. Unregistered owners, changed buses and detailed
history/tracing retain individual writes, preserving their observation points.

The firmware HLE group also replaces `GXSetTevOrder` at `0x8134D934` with
native field packing adapted from Aurora. It supports stages 0--15, ordinary
MEM1 GXData, the SDK's color IDs/null, texture coordinate IDs/null and texture
map/disable/null values through `0x107`. Invalid pointers, changed code,
unsupported inputs or overlapping GXData/pointer/color-table storage use the
original static routine. It reads the live channel table, writes the actual
texture-map/order/dirty words and emits the ordered BP bytes through the real
gather pipe. Nonvolatile EABI registers and continuation remain intact; dead
scratch-register values are not caller outputs. The private firmware oracle
checks 4,096 input cases for exact GXData bytes, FIFO writes, retired-cycle
cost, CR and XER, and rejects a raw mutation of every bound instruction byte.
Selecting `--lle firmware` retains the original native firmware routine.

The native clock scheduler accumulates elapsed device time across short CPU
blocks, flushing at 4,096 core cycles (8.43 us), before MMIO observations and
at debug/run boundaries. A longer native idle slice flushes immediately after
that slice. TB/DEC and native CPU instruction accounting still advance per
block. Register writes flush preceding device work before changing the device;
FIFO writes only enqueue ordered bytes for the separately bounded consumer.
No elapsed time, instructions, frames or completion work is dropped. The
reference retains per-block device servicing. The native scheduler is under
BIOS qualification; its unit check covers elapsed-time conservation, forced
reads, large idle slices and reentrant flushes. Logs report queued/flushed
core cycles and pending debt so incomplete retirement remains visible.

Native text/GX emitters can submit a stable host byte batch to the registered
gather pipe. The original32-byte burst routine still owns FIFO RAM writes,
write-pointer wrapping, CP/device effects and the burst journal. This removes
component-by-component MMIO lookup without skipping a command. Registration
belongs to one CPU and its exact bus; another CPU, a changed bus or detailed
MMIO tracing retains the original scalar writes. The public gather test covers
all32 initial partial counts, mixed widths and FIFO wrap; route94 executed
7,554,893 bulk submissions while preserving all five prior frames and30s PCM
exactly. Firmware LLE builds retain their original instruction/MMIO route.

Retail FIFO commands drive the adapted renderer. GPU EFB copies materialize
actual YUY2/tiled bytes in machine-owned MEM1 before ordered PE effects.
Display copies preserve the EFB outside their actual clear rectangle. The IPL
renders vertical bands with different raster origins; VI presents the composed
framebuffer rather than presenting each partial copy. Two-row texture matrices
consume their two initialized rows; an unwritten unused row is not a failure.

Display copies capture cropped GPU band textures and ordered partial clears.
CPU materialization batches those snapshots into one reusable staging buffer
at PE/token, texture-copy, VI and explicit-read fences. Copies precede the
corresponding PE effect. Initial framebuffer settling happens after Aurora's
first window pump so copies bind the actual native-sized attachment.
The GPU encodes display bands directly to tightly packed YUY2 using the same
integer BT.601 operations as the former CPU conversion. This halves staging
traffic and removes repeated CPU pixel arithmetic. VI scanout similarly
decodes the actual guest YUY2 bytes on the GPU; it does not substitute an EFB
image for composed MEM1 scanout. Real-device tests compare arbitrary colors,
clipped/non-video-range inputs, odd strides and workgroup-edge dimensions.
First rendering-state writes still reach GXCore. Identical resolved texture, TEV
combiner/order, channel-count, blend/depth and alpha-test state need not dirty
its replay list; resource/TLUT packets, aliased TEV color registers, event
registers and machine notifications remain ordered. The donor's primitive
batching also accepts direct-vertex geometry here, retaining its layout/XF
identity checks, per-primitive topology and resource/copy boundaries. No
interpolated-frame identity is needed: this service presents actual VI frames.

Repeated identical texture resource bindings can share a draw batch within
one FIFO service entry: CPU/DMA writers cannot run concurrently with that
entry. This assumption ends at every new entry, TLUT/copy notification and
GPU-to-MEM1 write. Texture identity includes the map, byte range, format,
dimensions and palette. Hardware texture-cache placement registers remain in
the frontend and machine notifications; GXCore does not consume their values,
so rotating those cache regions need not invalidate native rendering state.
Actual GPU checks cover retained geometry, cache-region notifications and a
CPU texture rewrite immediately after the entry boundary.

Each completed band can be submitted before the CPU prepares the next one,
while CPU-visible materialization still uses the combined completion fence.

GNU builds enable link-time optimization for the small host runtime modules,
allowing per-block checks and device helpers to inline across source files.
The large generated CPU chunks remain ordinary compiled objects. Other
compilers retain ordinary compilation; `GCNLLR_RUNTIME_LTO=OFF` also builds
the same caller interfaces without this optimization. Completed build receipts
record the effective selection. No additional host ISA requirement is added.

Normal machine-native launches disable high-volume block/MMIO/GPR history.
`GCN_DEBUG_HISTORY=1` restores it for diagnostics; history queries explicitly
report when unavailable. Native CPU/DSP miss journals, advancing execution/XFB
counters, device-event rings and real audio delivery counters remain active.
The reference launch keeps detailed history enabled unless explicitly disabled.

Native FIFO consumption batches actual guest bytes every 6,144 core cycles
(12.65 us) into at most 16 KiB, preserving CP wraparound, breakpoints, enables
and real distance/pointer updates. Forced observations drain pending bytes.
The reference consumer still executes its original per-dispatch path. This is
a build-selected HLE scheduling approximation, not an omitted command path.
Native FIFO tests compare CP state against individual chunk consumption and
exercise wraparound, breakpoint, disable, invalid-range and submission failure.

Native texture reuse uses machine-owned MEM1 write epochs. The Windows native
build allocates MEM1 with OS write-watch so raw generated stores, block copies
and DMA writes all participate, without requiring every writer to call a dirty
hook. Queries run on the emulation owner thread; shared page versions retain
changes across overlapping queries. The service memoizes queries only within
a synchronous FIFO entry and discards that memo after its own GPU-to-MEM1
writes. Unavailable tracking, other hosts and the reference allocation retain
actual-content hashing. An unknown epoch cannot qualify an unchanged EFB-copy
shadow. The GPU contract checks generation reuse, CPU rewrites affecting the
next actual draw, and the content-hash fallback. Cache counters accompany the
run log; these checks alone do not establish BIOS speed.
The native build fixes device/DSP execution to the synchronous path. The old
experimental `GCN_DSP_THREAD` setting cannot enable a concurrent MEM1 writer
under this service contract.

GPU readback uses a reusable staging buffer and actual completion-event waits.
Windows deadline-bearing CPU/render threads request MMCSS Games scheduling,
reverted on the same threads at shutdown. Other hosts retain their normal
scheduler. The general GPU fallback shader is compiled before firmware time
starts; specialized pipelines may compile behind that functioning fallback.
Interpolation and presentation enhancements are disabled.
The GPU backend is selected at build time (`native_services_build.py
--backend auto|d3d12|vulkan`); Windows auto uses D3D12. An unavailable requested
backend fails instead of qualifying a silent fallback. Hardware contract
checks enable GPU validation and robustness. Both D3D12 and Vulkan pass the
exercised checks, but neither backend alone establishes BIOS performance.

Real WASAPI delivery is enabled for paced tests and muted at the audio-session
level. Owner playtests use a normal window and normal audio. Hidden tests
ignore the live controller so debug input remains reproducible.

## Evidence and outstanding gate

Each run records its binary/service identities, boot route, timing model,
native execution counters, actual XFB captures, VI fields, framebuffer
publications, host-present intervals and audio queue/underrun counters.
`frame-times.csv` records actual completed presents. VI cadence alone does
not establish firmware rendering cadence, and a nonzero WAV does not prove
continuous delivery or fidelity.
On Windows, `execution_state.host_thread_cpu_ns` records emulation-thread
user/kernel CPU time at the query boundary when `host_thread_cpu_available`
is true. Endpoint deltas help separate CPU work from elapsed waiting or host
preemption; they exclude the render worker and are not a system-wide load
measurement. The execution hot path does not collect this diagnostic.

The gate remains incomplete until cold boot and all exercised BIOS screens
show clean, responsive output with sustained normal guest speed, no missing
native code, presentation drops or audio underruns. Current evidence and
known failures are maintained in [STATUS.md](../STATUS.md).
