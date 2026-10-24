# BIOS implementation and validation

The current gate is real reset/IPL boot and pristine BIOS operation. Wind Waker
is deferred until that gate passes. BIOS runs omit the disc; no game executable,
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
Native DSP execution is deferred as `beads-dvy.1.2`; the current audio path still
executes DSP microcode in the LLE interpreter. A future native DSP backend must
meet the mailbox, DMA/ARAM, interrupt, timing and PCM caller contracts.

The current DSP core deliberately uses an interpreter-only `DSPEmitterBase`
shim. Its pinned Dolphin source already has a native x64 DSP JIT, including
register allocation and instruction emitters; see the upstream
[DSP emitter](https://github.com/dolphin-emu/dolphin/blob/6de526c684ee6dd8b6fc3447dae858ae480ccbb5/Source/Core/Core/DSP/Jit/x64/DSPEmitter.cpp).
That is a viable GPL donor, but needs the Common x64 emitter/ABI dependencies,
code-cache/upload invalidation and validation. It generates code at runtime and
includes interpreter fallback thunks. It is not an already-integrated static DSP
backend. An own static compiler can reuse instruction semantics, but code
generation, uploaded-code identities, loop/exception/cycle behavior and caller
contract checks make it a separate implementation task. No native DSP speedup
is currently claimed.

The native build uses instruction-derived CPU timing. The imported reference
dispatcher still defaults to its historical uniform per-block timing; use
`GCN_CYCLES_DERIVED=1` for its instruction-derived comparison. Uniform timing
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

The native build also substitutes verified SDK matrix copy and concatenation
entries with portable host operations adapted from Aurora. The caller contract
is aligned ordinary MEM1 3x4 floats with finite normal/zero components of
magnitude at most 65,536, GQR0 float loads/stores and the ordinary FP mode.
It preserves nonvolatile EABI registers, LR/SP, output layout and reservation/
native-code invalidation effects; scratch registers and dead stack contents
are not an API. Unsupported inputs continue through the original compiled
routine. Selection remains at build time; the reference executes that routine.
Live function hashes and the concatenation constant pair are checked on entry.
Matrix copy is exact for eligible values; concatenation permits normal float
rounding differences. The optional private-fixture matrix test executes the
actual supplied firmware in an isolated instruction oracle: 4,000 copy/concat
and in-place cases pass, maximum absolute difference 0.0000191 for tested
components in [-10,10]. This is bounded evidence, not every float case.

The native clock scheduler accumulates elapsed device time across short CPU
blocks, flushing at 1,024 core cycles (2.11 us), before MMIO observations and
at debug/run boundaries. A longer native idle slice flushes immediately after
that slice. TB/DEC and native CPU instruction accounting still advance per
block. Register writes flush preceding device work before changing the device;
FIFO writes only enqueue ordered bytes for the separately bounded consumer.
No elapsed time, instructions, frames or completion work is dropped. The
reference retains per-block device servicing. The native scheduler is under
BIOS qualification; its unit check covers elapsed-time conservation, forced
reads, large idle slices and reentrant flushes. Logs report queued/flushed
core cycles and pending debt so incomplete retirement remains visible.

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
