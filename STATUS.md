# Implementation status

2026-10-31 G01 work is active and unpromoted. A generic, title-metadata-driven
native graphics transaction producer is wired through the normal DOL/REL and
shared firmware/title CPU build. Original operation bodies remain selectable
by omitting `--graphics-operations`; defaults and accepted controls are unchanged.
Bounded prototype evidence covers34/35 original/native operations. The full
929-action CPU build now completes with346 recorded input checks and no
mismatches; it is built, not runtime-qualified. A separate owned-host boundary
candidate also builds. Rendered ABBA595 now completes real boot and gameplay:
18.04 control versus18.21 candidate updates/sec under65-68% host CPU load,
about+0.9% throughput/-1.7% CPU cost, neutral/inconclusive. Zero CPU/DSP
interpreter/misses and unchanged source/copied cards are retained; audio
underruns remain substantial. This stage still publishes FIFO bytes. The
earlier28.9953 versus29.9321 lighter-load comparison is not a matched control.
The10-second native-map profile616 now completes:483/650 main-thread samples
are in the CPU module, including343 in generated chunks and30 in dispatch;
27 are in native graphics. Stored guest PCs are dispersed across operations,
not one dominant missing native kernel. These are diagnostic samples, not
inclusive cost or a predicted speedup. No default/pin promotion or full-speed
result. The wider video/audio/GPU private-boundary host619 builds and passes48
bounded VI comparisons. Rendered ABBA624 reduces native turns about53% but
shows no useful speed gain:27.34 control versus26.96 candidate updates/sec,
mixed pairs under changing load. It remains unpromoted; normal-workflow patches
are unapplied. Zero timed GPU materializations shifts the next assessment to
wider native CPU/MEM1 dataflow, without assuming the per-access guard is the
entire cost. SERVER completes69 exact instruction attributions under
beads-dvy.1.8. Protected-page probe659 completes but causes1,252 materializations
over250 game updates; reject it and park its eager/faulted build before spending
on full compilation. Portable exact-byte ownership665 passes163,728 bounded
comparisons after correcting transient replacement accounting. Host672 builds;
the actual full static CPU668 is building. No speed result or default adoption.
See [G01](docs/G01-ASSESSMENT.md) and [S01](docs/S01-ASSESSMENT.md).

Owner checkpoint, 2026-10-28: **BIOS B01 passes user validation. Wind Waker is
next.** Preserve the accepted direct Aurora BIOS baseline and stop further
BIOS-only tuning. Remaining broad qualification and experimental CPU work are
recorded in [the deferral list](docs/DEFERRED-QUALIFICATION.md); they do not block
game integration. Maintain the LLE/HLE contract and fix concrete regressions.

Direct Aurora texture-copy integration now passes focused real-GPU502 checks:
GPU-native sampling, CPU overwrite, overlaps/eviction, tiled bytes and padding,
I4/I8, Z16/IA8, incompatible-view materialization and terminal-error propagation.
RGB8 alpha observations/destination factors preserve ordinary source-alpha
blending. Native pointer resolution no longer forces a download before checking
for a live GPU producer. The next step is the reproducible integrated title
build and actual reset/IPL -> disc/apploader -> DOL/REL -> controllable Wind
Waker owner validation with normal window/audio and preserved saves. The cached
eager-memory title CPU is incompatible with deferred copies; rebuild the guarded
shared CPU/firmware module through the normal producer. No new game performance
or visual result is claimed.

The BIOS implementation and retained evidence follow:

- Native Aurora command processing, compatible geometry/resource batches and
  shader/render submission are now the normal default. The old packet frontend
  and GXCore state/vertex preparation owner are excluded from the fast native
  translation unit. Shared GPU copy and presentation kernels remain.
- Machine, standalone-service and title producers select the native renderer.
  The title flow records and forwards the renderer identity. Packet rendering
  remains an explicit comparison build; the software-GX LLE floor remains
  separate and buildable. Current mixed-provider qualification is still owed.
- Cold native shader compilation previously dropped draws; blocking compilation
  fixes that correctness issue. Repeated LOAD_TLUT1 transfers must execute even
  if their control word repeats; the source or source address may have changed.
  The current default contains both fixes.
- Default466 passes focused GPU467 (cold draw, copy/depth ordering, eight frames
  of14-byte direct vertices, changed C8 palette loads). All33 title workflow
  checks pass. Real Card468 completes A-B-B-A with normal guest clocks and
  native DSP HLE audio: packet46145.81/46.26 versus Aurora46660.63/62.77 VIHz.
  Mean throughput improves about34%; CPU cost falls from22.53?22.79 to
  16.93?17.14ms/field. CPU/DSP interpreter and miss counters stay zero; source
  cards are unchanged. Captured menu text and animated Link icon are present.
- Follow-up native vertex preparation caches the CP/VCD/VAT layout, bypasses
  scans for direct geometry and accumulates only actual indexed fields. Portable
  tests and hardware473 pass (including descriptor, index-width, format, array
  base and stride changes). Real Card474 images match the reference exactly at
  all three captured checkpoints. Throughput is mixed/neutral (means54.76 vs
  55.32VIHz); lower processCPU cost is not a proven user-visible speed win.
- Fresh Aurora profile470 identifies native firmware/services as the larger
  remaining group. Experimental `bios_module_build.py --native-calls` adopts
  the donor direct native call/return transformation for actual firmware ranges,
  preserving existing HLE hooks and owner boundaries. Compiled reference cases
  for return values/state, budgets, owner boundaries and depth pass. CPU476
  completes real boot/Card478 with89,196,384 approved native edges, zero CPU/DSP
  interpreter/misses and three byte-identical framebuffer checkpoints. A75.30/
  70.67 versus B75.30/72.00VIHz is neutral/inconclusive; no default promotion.
  A subsequent source guard rejects interposed host callbacks; its compiled
  contract passes but that guard is not part of the measured476 binary.
- CPU execution is already static/AOT with low-level CPU semantics. Native
  SDK/font/layout/GX services are HLE; native code and HLE are not synonyms.
  Owner authorization permits replacing any HLE aggregate, including its ABI
  adapters, while retaining functioning build-time LLE counterparts. Existing
  implementations and their internal representations impose no preservation
  requirement. Current route evidence is not exhaustive CPU correctness proof.
- Experimental `--firmware-sampler native` replaces the whole GXInitTexObjLOD
  instruction replay with Aurora-derived native field computation and batched
  memory outputs. Oracle486 compares55 sampler cases against original AOT CPU361,
  matching architectural state, full RAM, FIFO and charged cycles. Real Card484
  executes670,481 calls with zero interpreter/misses and three exact framebuffer
  matches. A48.81/50.86 versus B48.71/49.76VIHz establishes no win; CPU cost is
  mixed. The sampler remains `reference` by default. Correctness evidence alone
  does not qualify it as an HLE performance adoption.
- This is a short BIOS performance result. The1.30x execution-headroom target,
  paced/endurance audio, native save/reload and current mixed-LLE substitutions
  remain deferred. Direct texture-copy integration now passes focused GPU502;
  the new renderer is not yet qualified on the actual title route.
- `tools/playtest_native_bios.py` prepares a normal-window, real-audio owner
  handoff from verified receipts and an isolated card copy. It releases injected
  input and leaves the process running. Owner reports "Looks and sounds right" and "This is flawless." Calendar
  navigation is also visible in their screenshot. This passes broad owner
  rendering/audio review, not endurance/headroom. Their title-bar placement
  complaint is fixed in source for future builds (OS placement plus decorated
  frame clamping to monitor work area); current owner window is untouched.

Evidence: `G:/Temp/Codex/gcnllr/diagnostics/services356-critical-path`, especially
`pipeline-468-results.json`, `interleaved468`, `fixture467-aurora` and frozen
`recompcore-system/bios-native-aurora466-host/native-build.json`. Changes remain
uncommitted. Earlier unsuccessful experiments below are historical evidence.

## Earlier checkpoints (superseded by the current work order)

2026-10-27 preceding active goal superseded the deferral below: execute
[the BIOS native-pipeline goal](docs/GOAL-BIOS-NATIVE-PIPELINE.md), with short
performance gates before broader correctness qualification; Wind Waker parked.
`beads-dvy.1.3` is in progress. Neither the replacement draw sink (379/381)
nor the later owner-page/FIFO bundle (388) has a qualified performance win.
The original renderer and its direct-vertex fusion are retained. The separate
experimental `native-gx-inline` provider now runs whole GX calls inside the
AOT turn with staged memory effects; its 386 apparent gains are confounded
by substantially different host load and are not proven improvements.
Fresh382 profiling points to native BIOS execution and memory services.
The combined389 CPU build now composes the pinned donor's lean-memory and
deadline passes with behaviour/return-range execution, previously separated
only for measurement. It retains guarded GPU memory observations and the
existing buildable providers. No candidate is promoted; normal-speed,
headroom, sustained audio and correctness acceptance remain open. Raw evidence:
`G:/Temp/Codex/gcnllr/diagnostics/services356-critical-path`.

2026-10-27 owner checkpoint: BIOS accepted as good enough for now; return to
Wind Waker. Remaining Card slowdown, pacing/audio underruns and resize
qualification are deferred in [gcnllr#1](https://github.com/mstan/gcnllr/issues/1)
and central `beads-dvy.1.3`. Do not resume BIOS tuning unless directed or it
demonstrably blocks a title. This is a scope decision, not a full-speed/audio
gate pass. Latest normal-audio handoff is private `bios-owner376`; it includes
experimental owner-published memory/batched native writes and the640x480 EFB
aspect-fit resize correction. N38 Card fixed-work pairs show modest/variable
changes, not a qualified game gain; paced candidate testing was stopped for
the owner. Preserve raw evidence and validate game performance before adoption.

2026-10-27 latest checkpoint: Card-page speed/audio remain unfixed. The optional
`native-gx` whole-function provider adapts the pinned donor's native register
replay to 14 verified BIOS ranges. An original AOT oracle matches 11 captured
functions exactly; three conservatively decline unchanged. Short deadlines,
actual reset/controller boot and zero CPU/DSP interpreter/miss checks pass.
Same-turn continuation keeps deadline queries free of execution effects.
Matched Card results are mixed/inconclusive and paced tests still underrun
under heavy load; the candidate is not promoted and is not a smooth-playtest
handoff. N35 native RAM also has no qualified gain. N05 native block-budget
and return-dispatch work gives modest/load-sensitive changes; its Card sample
is54.85 fields/s with underruns, Options59.66 without. Reassess a larger
demonstrated runtime cost before more local tuning. WW remains parked.
See [current measurements](docs/BIOS-LOAD-RESULTS.md).

2026-10-27 Card-page follow-up: Exact GX helper admission
costs replace the overly conservative2048-cycle gate. The fixed native BIOS
module now supports actual donor `lean` blocks and `lean-memory` RAM/deadline
passes; original/prepared paths remain selectable. Lean's matched Card CPU
samples improve5.7/7.3%, but paced Card43.78VIHz/490 underruns still fails.
Build-selected `--gx-completion owned` retains immutable observed generations
and host encoding-error acknowledgement, moving the physical GPU execution
wait to actual observations. The original `physical` provider remains available.
The tested359 exact-binary GPU contracts pass; later relinked binaries require
their own qualification. The initial asynchronous completion
prototype removed a measured1.76ms wait, but did not establish full-speed Card;
it is superseded by the error-acknowledged provider. The lean-memory kernel
built but did not establish a runtime gain. No default/pin promotion; WW
remains parked. Evidence: `diagnostics/services356-critical-path` outside Git.

2026-10-27 native access/queued VI experiment completed. Build-time
`--firmware-access checked|spans` and `--gx-submission segmented|batched|queued`
retain independent replacements. All four same-source configurations boot;
actual GPU and native memory-effect contracts pass, with zero CPU/DSP
interpreter/misses on16 BIOS routes and preserved source cards. Queued VI
removes3602 full-route explicit worker joins and reduces its call from roughly
1 ms to0.07 ms. Card's first combined pairs improve8–11%, but later combined
and Options samples are mixed under changing load; native spans have no
convincing isolated gain. No default/pin promotion or broad performance claim.
Paced Card remains39.2–39.5/59.94 fields/s with513/510 underrun requests;
full-speed/normal audio remain open. Endpoint timing now includes actual GPU
scanout completion. See [N32 results](docs/BIOS-LOAD-RESULTS.md). WW stays parked.

2026-10-27 combined graphics submission bundle implemented: immutable display
encoding stays in the current Aurora packet; resource publication no longer
joins the worker; ordered blocking completion uses one handoff. Build-select
`--gx-submission batched` with composed copies, or retain `segmented` alongside
the other optimizations. Whole/sliced copy ownership remains independent.
Both normal current-source builds boot Card, and actual GPU mixed-provider,
copy-filter/clear/halo, texture, early-read and ordering checks pass. All ten
BIOS routes retain zero CPU/DSP interpreter execution/native misses and protect
source cards. Fixed-work Card pairs show +13.68%/+6.77% throughput and
9.99%/2.61% CPU savings; Options +14.81% throughput/9.60% CPU saving. Changing
heavy load limits precise attribution. Zero publication joins and zero timed
downloads are verified. Paced Card improves 29.51 -> 34.92 fields/s but still
underruns; full-speed/audio acceptance remains open. See
[the bundle results](docs/BIOS-LOAD-RESULTS.md). Default submission remains
segmented; no title pin/game qualification. Wind Waker remains parked.

2026-10-27 Card slowdown diagnosis: the current frozen sliced build measures
36.03 guest fields/s and 25.02 ms process CPU/field in a fresh 720-field rendered
interval, with mean host busy load 70.47%. Zero timed resident downloads and
zero CPU/DSP interpreter execution/native misses. Separate diagnostic stacks
identify Aurora frame/staging recycling sleeps (115/962 samples) and render
worker handshakes (80/962), alongside substantial native firmware and graphics
CPU work. Audio frames per guest field are normal, but slow simulation supplies
only about 19.2k PCM frames/host second against 32k needed. This is diagnosis,
not a new speedup or quiet-host/full-speed claim. Next target is coarser graphics
submission/resource publication and native firmware GX/service work, preserving
observable ordering and buildable replacements. See
[the measured attribution](docs/BIOS-LOAD-RESULTS.md). No runtime code changed;
all diagnostics stopped. Wind Waker remains parked.

2026-10-27 sliced-ownership follow-up: tracing found 2,156 of 2,163 BIOS downloads
were preservation of partially overwritten GPU copies. Dense display copies
now retain bounded surviving GPU intervals. Late reads write only those
intervals, preserving newer GPU and CPU bytes. Whole-copy ownership remains
build-selectable with `--copy-owner whole` while retaining composed VI, native
CPU/SDK, scheduling and other GPU optimizations. `auto` selects slices only for
the composed group. Both use the same caller contract; no live switch exists.

The attribution route drops 2,163 maps to 13. All measured sliced steady-state
intervals have zero materializations. Four earlier Card/Options pairs favor
slices, but changing heavy load prevents a precise gain claim. A final identical-
source, copy-owner-only 720-field pair records +3.21% throughput and 0.43% less
CPU time; treat that small sample as provisional/neutral. Full-speed/audio
acceptance still fails. Byte-oracle, real GPU, machine masking/VI, whole-copy
and PE checks pass; native counters and source cards remain clean. See
[the ownership results](docs/BIOS-LOAD-RESULTS.md). Wind Waker remains parked.

2026-10-27 demand-readback/batching follow-up: composed copies use separate GPU
completion events and enqueue CPU transfers only when the memory owner demands
bytes. Small FIFO/device quanta no longer wait unless a PE notification needs
ordered retirement. Explicit drains, observations and bounded backpressure
remain. Actual GPU/owner/filter/texture/failure checks pass; the eager streamed
replacement rebuilds and passes its ordering/byte contract.

Twenty-two additional real-reset routes ran. Full-route maps fall from 4,327 to
2,883; retirement barriers fall from roughly 4,348 to 1,441. Demand-readback alone
is neutral on Card and mixed on Options. Combined batching records small paired
CPU savings (Card 3.44%/3.06%, Options 9.73%/0.22%), with mixed wall throughput and
changing machine load. No large qualified speedup, full-speed/audio acceptance,
default or title pin is claimed. Native counters, original cards and static menu
captures pass. Evidence: private diagnostics/services348-demand-readback and
services349-copy-batching; [results](docs/BIOS-LOAD-RESULTS.md). Wind Waker parked.

2026-10-27 immediate BIOS load batch complete:28 real-reset routes executed
without the CPU-load cutoff, including8 paired throughput comparisons and4
paced audio checks. Native counters and source cards pass throughout. N15
composed scanout establishes no speed gain;6of8 paired CPU samples favor the
streamed control amid substantial variation. All paced audio checks underrun.
The composed group removes about one third of RAM materializations but still
queues/maps every GPU readback. No promotion; no retry remains active. See
[the load results](docs/BIOS-LOAD-RESULTS.md). Wind Waker remains parked.

2026-10-27 load testing resumed by owner. A current-source ABI10 streamed
control is built and frozen; its runtime sources, firmware and apploader match
the composed candidate, with only the copy-provider selection changed. The
first reservation attempt encountered a genuinely held shared benchmark file
(Windows error32), so no timing samples ran. The BIOS-only hidden/muted N15
comparison is queued for30-minute reservation/load checks. Wind Waker remains
parked. Live queue/evidence: private diagnostics/services347-load-testing.

2026-10-27 owner checkpoint: runtime/load testing is deferred. The queued
benchmark controller was cancelled before any attempts; no automatic retries
remain. [The prepared optimization matrix](docs/OPTIMIZATION-MATRIX.md) audits
30 opportunities, including11 existing build-time A/B recipes, explicit missing
implementation/fixture scenarios, mixed LLE checks and parked title gates.
Plans do not build or launch. Fixed-work BIOS measurement is now a supported
tool option with synthetic validation; no new runtime gain is established.

Latest native candidate, 2026-10-27: the normal `--gx-copies composed` group
combines retained GPU generations and mixed VI composition with asynchronous
readback. Real BIOS/Card route344, actual GPU/owner/PE checks and22 framework
workflow checks pass; no CPU-module source input changed. The software/original-
SDK/coupled/eager opt-out also boots Card (338). Original saves are unchanged.
The preceding synchronous VI comparison339/340 did not establish a gain and
exceeded the load limit. Revised throughput/audio remains unmeasured; the
30-minute resource gate was cancelled at the owner checkpoint above. No
default, pin or Wind Waker qualification is promoted.

2026-10-27 native-service exploration: a CP observation provider removes
unnecessary raster fences, and a larger ABI10 VI provider composes cropped
GPU generations with CPU-owned rows without first downloading those GPU rows.
Actual GPU comparisons and focused ownership/order tests pass. Real BIOS/Card
route337 executes1081 native scanouts with zero CPU/DSP interpreter execution
or native misses; the root/Card captures match prior output and the source
card is unchanged. Two other materializations per field remain. CP comparisons
favor the candidate but are load-confounded; native-VI throughput/audio remains
unmeasured. Software/original-SDK opt-out qualification is in progress. No
default, framework pin or Wind Waker performance claim is promoted. See
[the native BIOS pipeline](docs/BIOS-NATIVE-PIPELINE.md).

Current source integration, 2026-10-26: normal builds now produce a BIOS-only
fixed CPU/guarded physical24-MiB MEM1 module and separate eager/streamed hosts.
The module includes no title code or seeded RAM. Firmware contracts and21
workflow checks pass in the main checkout. Real execution/audio qualification
of these normal builds is pending a resource-gated comparison. The latest
private complete CPU route measured47.7 VI Hz and still underruns; no default
or title pin is promoted. Prepared hot blocks established no gain; older305
was retired unmeasured. See [the native BIOS pipeline](docs/BIOS-NATIVE-PIPELINE.md)
for current build choices, limits and evidence. Older pending-build notes below
are superseded by this checkpoint.

Latest BIOS checkpoint, 2026-10-26: full BIOS font/GX/math substitution312/315
reaches Memory Card at38.65/37.90 VI Hz, versus30.42 for the intervening original
control314. Native counters and source-card preservation pass, but every paced
interval still fails normal cadence and audio delivery. The normal build-selected
SDK wiring and its current-ABI caller checks pass; a cold full host is unqualified.

The next CPU adoption shares the existing module CPU/MEM1 and uses BlueWake's
fixed-storage, inline floating-point and gather pipeline. It does not seed guest
code/data or bypass reset. Partial candidate316/route317 reaches44.05 VI Hz,
0.736x guest-clock throughput, with240 underrun requests in6 seconds. Actual
reset/BS1 bytes, BIOS/controller captures, zero CPU/DSP interpreter execution and
zero native misses pass. This remains a failed cadence/audio check. Complete
candidate318 is building all firmware chunks and a native owner-boundary loop;
its retail apploader arena is deliberately excluded from cached firmware dispatch.
No default, title pin or owner handoff has been promoted. These BIOS results do
not establish a Wind Waker speed improvement.

Checkpoint, 2026-10-26: the build-selected independent device domains and
streamed GPU-copy group now build through the normal workflow. Actual GPU
byte/stride/PE/overlap contracts pass. Software graphics with coupled/immediate
services also builds, passes its contracts and boots the real BIOS route.
All checked routes have zero CPU/DSP interpreter execution and native misses;
the original card is unchanged. The software mixed floor shares DSP HLE.

Actual captures exposed a timing defect in the first asynchronous candidate:
the BIOS remained in its intro while the floor had reached the menu at the
same VI field. Waiting for submitted work at the earned GPU boundary fixes
the observed progression and control route. Candidate292 reaches the menu at
field600 and Options at1100. It preserves batching without flushing unrelated
draw assembly at each handoff. These paused functional checks do not measure
runtime throughput, steady-state audio or endurance. Owner check294 fails:
audio is slow/crackly across screens, especially Memory Card; intermittent
Memory Card slowdown is suspected. A brief read-only sample295 confirms
21.10 VI fields/sec, 0.352x guest-clock throughput and822 audio underrun
requests over10.09 seconds at40--62% system busy. This establishes real
underproduction, not merely an audio-buffer problem. No default/title pin is
promoted and no speedup is claimed. Profile296 identifies excessive fine-grained
CPU/FIFO-worker handoffs. Owner-thread translation297 preserves the GPU worker
and actual copy/PE contracts. Brief paced checks299/298 reach19.56/26.36 VI Hz;
both fail cadence and audio. Source/title workflow wiring and GPU contracts
pass. Owner-path profile302 reduces wait attribution from46.9% to14.2%; native
firmware chunks now dominate. Coupled/eager control303/304 also fails at28.26
VI Hz with258 underrun requests in6.015s, confirming a broader firmware cost.
No repeated owner check is requested for this known failure.

The next coherent adoption is BlueWake's prepared native block pipeline.
`--firmware-blocks prepared` builds separate source-verified firmware bodies,
preserving every guest-PC store and exact original deadline-refund paths.
`reference` retains the original static bodies. Focused executable comparisons
pass45,486 budget/deadline/refund cases, plus workflow selection checks.
Candidate305 prepares35,338 blocks and is compiling with one below-normal
worker; actual BIOS/audio route306 is pending a completed build. This is static
source specialization, not interpreter/JIT execution. No speedup is claimed.
Streamed copies still require guarded CPU memory; eager CPU compatibility and
new title/gameplay qualification remain open.

Follow-up307 finds that the current firmware CPU route does not call the older
native BIOS font/GX/matrix providers which supported the earlier near60-Hz
menu results. Those are distinct from the title module's SDK selection.
An isolated adaptation now compiles the maintained provider algorithms against
the current CPU ABI. Their existing ROM-free caller-contract checks pass, and
all17 entries have uncharged native block boundaries suitable for guarded
substitution. The original static bodies remain the fallback. A private
six-chunk candidate is compiling alongside305 without changing that build's
source inputs. Dispatch-only subset308 executes9.44M provider calls on the real
BIOS route309 and reaches the menu/card screen with clean native counters and
an unchanged source card. It still fails at27.02 VI Hz with258 underrun requests
in6.032s; no gain is established. Profile310 still attributes broad native
firmware work. The principal BIOS idle loop already has a stable-RAM/deadline
fast-forward in the current generated code; repeated idle polling has not been
demonstrated as the dominant remaining cost. Full entry coverage, normal build
integration, BIOS timing/audio and comparative gain remain unverified.
See [cooperating services](docs/COOPERATING-SERVICES.md).

The later alternating comparison280--283 stopped at the owner's check-in.
Completed controls281/282 measured31.395/30.345 actual updates/sec, with0/141
timed underruns and36.4/38.2% system busy. Observed280 measured28.095 at55.8%
busy. Observed283 never ran. This incomplete/load-mismatched sequence proves no
comparative gain; the previous271--274 sequence was also incomplete. The
queued controller and idle resource gate were terminated at the owner's stop.

Latest checkpoint, 2026-10-26: the private write-observed REL candidate255
completes real BIOS/apploader/DOL/live-REL boot and controller gameplay, then
measures36.875 actual updates/sec over25.46 seconds with zero timed audio
underruns. This is one provisional interval, below39/sec required headroom.
The subsequent combined native-boundary/target/deadline-cache bundle259/262
averages27.516 versus30.527 for controls260/261. Load differs between groups
(57.6% versus52.0% busy); the bundle establishes no gain and is not promoted.
All four real routes have zero CPU/DSP interpreter execution/native misses and
preserve the original card. Native cadence, sustained audio and ten-minute
representative gameplay remain open. Normal `--native-rel checked|observed`
host builds267/268 and real routes269/270 now pass. Both configurations execute
reset/IPL/apploader/DOL/live RELs, load the native card and move Link, with zero
CPU/DSP interpreter execution or native misses and preserved source cards.
These reuse CPU253 and retained generated firmware; cold title generation and
the final framework pin are still unqualified. Matched performance comparison
271--274 is in progress: first observed interval35.261 updates/sec, zero timed
underruns; remaining intervals are resource-held. No comparative gain is claimed.
Existing frozen candidates remain available. See the latest evidence in
[the performance burndown](docs/PERFORMANCE-BURNDOWN.md).

Owner resource clarification: builds are allowed at any time; use responsible
storage and bounded worker concurrency. Runtime measurements remain sensitive
to competing load. Do not interpret load-confounded intervals as speedups.

Normal source checkpoint, 2026-10-26: standalone Windows Clang/CMake passes
17 machine contracts, including checked/observed REL epochs, portable write
observation, GPU visibility, FIFO ownership, native module storage, firmware,
peripherals, ordered PE effects and clock/scheduler behavior. A fresh ROM-free
MinGW LLE reference build passes60/60 CTest entries, including103 Python source
and workflow checks. Its optional Melee save-import subtest lacks a fixture;
the remaining card checks run. Evidence: private diagnostics/contracts276-normal
and contracts277-reference. These support source integration and the maintained
floor; they do not qualify cold title generation, ten-minute gameplay or speed.

The latest isolated CPU/memory comparison is a material improvement:
guarded/eager/eager/guarded runs200--203 average19.707 versus25.196 actual game
updates/sec on the same eager178 host, about27.85% faster. Process CPU cost
falls56.326 to44.584ms/update; external machine load varies54--68%. The real
boot/title/save-load/movement route passes with zero CPU/DSP interpreter
execution/misses and preserved cards. Normal speed30, headroom39, steady-state
audio and endurance still fail or remain open. The exact reviewed eager adapter
now has a normal immutable preparation policy;29 real-overlay/source/CLI checks
and GCC/Clang memory contracts pass. Its normal cold title build and pin have
not yet been qualified. Donor actor-search ON/OFF runs212--215 differ by only
1.24% on average, so that shortcut is deferred. See the current
[performance burndown](docs/PERFORMANCE-BURNDOWN.md) for evidence and limits.

The new build-selected DSP engines and common AI/ARAM/AID hardware now pass
component contracts with both actual donor HLE and strict AOT DSP, under GCC
and the normal Windows Clang ABI. The AOT runs execute the official IROM with
positive native retirement, zero interpreter execution and zero misses. A
development interpreter independently reproduces a donor ROM-mail echo defect;
the bounded HLE adaptation fixes it. Real IFX tests also fix missing IRAM-out
DMA and reject invalid local spans instead of exiting the process. Shared
hardware checks cover mailbox publication, timed ARAM completion and mirror/HSP
behavior, AI interrupts, 32/48 kHz PCM ordering, AID reset and delayed events,
and terminal PCM-source failure. They are now attached to the normal machine.
The first common-HLE host builds without recompiling firmware bodies and passes
actual BIOS/controller checkpoints600--1100 with zero interpreter execution or
misses and an unchanged source card. Its first title route exposed synthetic
mailbox busy bits corrupting Zelda's zero sync payload. The corrected wrapper
preserves raw payloads; ROM-specific status reconstruction stays in the ROM
service. GCC/Clang negative/positive transport tests and actual ROM cases pass.
Frozen host162 completes actual BIOS controls and title boot/save-load/movement
(165/163), with zero CPU/DSP interpreter execution/misses and preserved cards.
The title run uses profiling and does not qualify performance/audio fidelity.
The actual AOT BIOS route166 retires177,841,454 native DSP instructions with
zero interpreted instructions or misses and a complete successful journal.
Strict title167 stops at an uncatalogued IRAM image. Development discovery
exposes and fixes a Windows decoded-table include-order ABI mismatch (24-byte
versus8-byte member pointers); GCC/Clang cross-TU/all65,536-entry checks pass.
The corrected discovery172 progresses into title DSP code, then rejects a
local DMA span. Trace186 identifies a fitting227-byte DRAM input whose odd
length alone triggers the rejection. Complete-word transfers, as in the donor,
now pass actual negative/positive IFX tests for both banks/directions on both
compilers, including unchanged tails and correct observer spans. Engine, mail
and decoder regressions also pass. Discovery189 completes the nine-checkpoint
route and supplies four actual IRAM images for a fresh AOT catalog. Strict
native title192 now completes BIOS/title/save-load/movement with 936,515,515
native DSP instructions, six bindings, zero CPU/DSP interpreter execution,
zero native misses and a complete journal. The same host passes BIOS controls193
with 177,841,780 native DSP instructions and zero fallback/misses. Both preserve
the source card. Actual framebuffers were inspected. These are functional mixed
DSP LLE checks alongside graphics/SDK HLE; full-speed gameplay/audio and
endurance remain open. See [DSP transport](docs/DSP-TRANSPORT.md).

The tested standalone audio components and their provenance are committed and
pushed privately as `e0d5893`, with mailbox/decoder fixes and their regressions
in `4836fd2`; odd-DMA correction and strict title/BIOS substitution evidence
are pushed as `9b6d1d5`. The new machine attachment and other ongoing
performance work are not included in that component commit.

The cold source stage now has an explicit `native_build.py --prepare-only`
mode followed by fresh DOL adaptation. Its tests exercise the pinned donor's
real pipeline control flow with synthetic producers, honest partial-action
receipts and preservation of unchanged prepared-source timestamps. Full cold
title orchestration, actual generation and framework pins remain open.

The current ABI8 software graphics replacement now passes integrated title
route196 and BIOS menu-control route204, with zero CPU/DSP interpreter execution
or native misses and preserved source cards. The inspected Outset framebuffer
renders Link's previously black materials correctly. It retains native CPU,
SDK and DSP HLE optimizations as a mixed build. This is a functioning slow
replacement, with broader rendering/audio and final-candidate checks still open.

The next integrated candidate extends immutable GPU ownership to tiled texture
copies. Native GX ABI8 distinguishes texture rows from XFB rows. Exact packed
RGB565/RGBA8 views sample the live GPU token before any RAM observer; other
views materialize and decode actual bytes. The actual GPU plus portable owner
fixture passes nonuniform tile bytes, non-primary RGB565 quantization, CPU
overwrite without rebind, incompatible views, stride padding, complete/partial
replacement, old-generation observation after the next GPU submission,
eviction while the FIFO publisher waits, and failure retaining pending memory.
The donor's unquantized RGB565 blit is fixed; its negative and corrected tests
are retained. The full CPU and host builds are complete and frozen. Repeated
routes146--149 retain zero CPU/DSP interpreter execution/misses and preserve
cards, but show no performance gain: new host19.3/20.8 versus control22.4/21.1
updates/sec under50.7--56.7% busy. Small checkpoint-state phase differences are
retained explicitly; exact state equality is not claimed.

The normal I8 conversion/admission build passes real GPU ownership, intensity
and filter contracts and actual boot/save-load/movement. Runs152--155 measure
23.2/19.1 versus21.7/22.3 updates/sec under35.4--63.1% busy; no reliable speed
gain. This scene still materializes three incompatible texture copies per
update. The actual layout diagnostic identifies IA8 from copy0x13 at320x240 and I4
from copy0 at128x128; the prior exact-I8 admission does not cover those views.

Actual CPU sampling attributes77.3% of main-thread samples to generated native
CPU code and11.6% to the host. This is diagnostic suspension sampling, not
throughput evidence. A private two-TU route157 retains the provider guards and
guest results, classifying nearly all excess J3D/rotation declines as trig/
cosine memory-stability failures rather than deadlines or FPSCR rounding.
Address route163 confirms the rejected trig reads are aligned cached-MEM1
spans rejected by conservative GPU ownership page flags. This alone does not
prove exact-byte overlap. A private trig-only candidate prepares those bytes
through the existing ownership callback while retaining polling, output,
alias and execution guards. GCC/Clang tests cover exact overlap, shared-page
non-overlap, padding, failure and both flag-storage forms. Actual game and
performance comparisons174--177 complete without a reliable gain: candidate
23.683/24.184 versus control25.279/23.713 updates/sec under21.0--29.7% busy.
The candidate is not promoted. It recovers calls without establishing lower
runtime cost. A larger eager-memory comparison is underway using preserved
native CPU generations; other code-generation/glue differences prevent treating
that comparison alone as isolated ownership-guard causality.

The eager178 host completes four strict native routes179--182. The preserved
pre-dispatch090 module averages25.515 updates/sec versus guarded116's21.062
(about21.1% difference) under41.0--45.6% busy; the older module also uses less
process CPU per update. This is a material generation/pipeline lead, not an
isolated guard result or a full-speed pass. The closer pre-resident096 check183
reaches24.363 at25.9% busy, but following guarded184 reaches17.959 at57.6% busy;
that pair is confounded by changing load. A current-source eager CPU experiment
is being prepared with explicit source identity and resident-host rejection.

The I8 mismatch is isolated with real uniform EFB copies and an identity
filter: all 28 raw/intensity control-bit cases pass the scalar floor, while
the original GPU fails eight. Its decoder ignores auto-conversion bit16 and
its floating luma approximation rounds full red to81 rather than82. The
privately rebuilt correction passes all28 cases and the existing ownership
and filter regressions. An additional private exact-I8 admission passes
nonuniform tile bytes, GPU versus RAM-decoded RGB and intensity alpha,
publication before PE, CPU overwrite without rebind and rejection of raw-R8
reinterpretation. The same fixture fails as expected before admission. An
initial fixture scale error and its diagnostic probe remain retained. Normal
source integration, component tests and actual title routes now pass as above;
no speed benefit is claimed.

The common CPU memory predicate now avoids arbitrary page loops for spans of
at most one page. GCC/Clang fixtures pass boundary/random comparisons and actual
memory-barrier behavior. Explicit native-memory refresh preserves the original
code-generation receipts and checks a complete current rebuild input inventory;
the rebuilt module must still be measured before attributing any speed recovery.
It is frozen as `predicate116-cpu` with verified inputs. Actual run141 on the
preserved resident103 host completes boot/load/movement with zero CPU/DSP
interpreter execution or misses and an unchanged source card. States and
framebuffers match control105 exactly at3322/3922; at4000 update counts match
but Link differs by about one movement step. That timing/phase difference is
retained explicitly; the run is not an exact final-state or performance pass.

The rebuilt guarded CPU and integrated GPU-resident XFB path now pass actual
reset/IPL, apploader, save loading and Outset movement. Alternating runs
105--108 reach resident 28.063/29.038 versus eager 26.685/27.652 actual updates/sec
with the same guarded CPU and GPU library, at 19.0--23.4% system busy. This is
about 5% in the bounded comparison; both fail normal speed, 39/sec headroom and
steady audio delivery. Resident intervals materialize no XFB bytes on the CPU.
All four retain zero CPU/DSP interpreter execution, native misses or unsupported
operations, clean teardown, 70 live REL bindings and unchanged source cards.
Actual framebuffer captures and separate presentation-gap statistics are retained.

The normal built GPU passes ordinary/threaded-resident and independent scalar
copy-filter contracts. A concrete BP53/54 vertical-filter omission is fixed,
including cropped boundaries and immutable pre-clear halo/parameter capture.
A separate VI regression proves and fixes stale scanout after ordinary CPU/DMA
writes or after resident ownership has already been retired. Unchanged RAM rows
still skip presentation; immutable resident tokens retain their fast skip.
Software-GX selection and its SDL presenter now complete actual mixed BIOS
navigation and BIOS-to-title save loading/movement (runs112--114). Movement
positions match the fast route at all three checkpoints, with zero interpreter
execution or native misses and unchanged source cards. Link's black materials
remain a visual failure. Separate negative/positive FIFO tests establish and fix
lost normal/konst TEV banks and pixel-to-pixel register contamination; the fixes
pass GCC/Clang; the repeated title result follows below. These functional routes do not
qualify floor audio, frame pacing or full rendering. The full goal remains open.

Run140 repeats the actual software-rendered route with the maintained TEV fix
rebuilt against the preserved ABI7 host. Link's black materials are corrected
in the actual captures; all three player/game-state checkpoints match run114,
with zero interpreter execution/misses and unchanged original card. The new
frames also closely resemble the fast105 captures (whole-frame mean absolute
RGB difference roughly 2--3 levels out of255). This is a private provider
rebuild used to verify the fix, not the pending normal ABI8 build, a performance
measurement, complete renderer qualification or audio acceptance.

Resumed burndown: the complete native operand-table module now passes real
BIOS-to-Outset routes. Alternating runs 076--079 measure baseline
28.218/29.936 versus table candidate 27.350/32.497 actual updates/sec, with
23.5--38.7% system busy time. This does not establish a reliable speed gain.
All four retain zero CPU/DSP interpreter execution, native misses and
unsupported operations; the candidate prepares 40,977 actual linked operand
words across 70 live bindings. Original cards remain unchanged. Real captures
show the expected controllable beach route; endurance and headroom remain open.

The pooled/event-driven texture readback candidate passes actual GPU checks,
but alternating runs 081--084 do not establish a substantial throughput gain:
candidate 30.237/30.688 versus baseline 30.717/29.101 updates/sec. Whole-stream
FIFO handoff also passes a single-entry 20,000-token ordering regression; its
profiled gameplay run is diagnostic, not an isolated performance comparison.
The dispatch-glue candidate measures 29.938 versus 26.563 in the first pair,
then 24.367 versus 24.692 as competing machine load rises to 64--71% busy.
That repeat does not establish a reliable retained gain. Raising priority
does not explain the performance gap either.

The larger current refactor retains immutable GPU XFB generations and maps
their actual bytes only when CPU/debug/DMA consumers observe them. Native GX
ABI 7 passes real GPU tests for immutable generations at one destination,
ordered publication before PE, direct scanout, exact YUY2 materialization,
stride-padding preservation and released-token rejection. The portable
ownership core passes GCC/Clang tests for overlaps, eviction and failure-safe
lifetime. CPU and bulk-observer integration is in progress; gameplay still
uses the eager path until those barriers and the built route are qualified.
Integration review added explicit native-image invalidation at GPU publication
and correct VI invalidation after CPU overwrite of an owned XFB. The focused
graphics contract passes. An expanded real GPU regression reproduces stale
cached texels against the first ABI 7 library. The corrected texture/palette
epoch and copy-shadow hashing guards now pass the isolated threaded GPU
contract, including the exact white-to-gray cached-texture regression. This
uses a separately linked provider and does not qualify integrated gameplay.
The full guarded CPU-module build has completed and its verified DLL/receipt
is frozen for comparison. Its functional route passes actual reset/IPL,
apploader, saved-game loading and Outset movement with the preserved eager
host: 70 live bindings, zero CPU/DSP interpreter execution, misses or rejected
bindings, unchanged source card, and actual captures. Two field captures match
the preserved control byte-for-byte; the later checkpoint differs by a game
update/position and is not claimed as an exact image match. This untimed check
does not qualify GPU residency or performance. The firmware-host build is
complete; its later integrated qualification is recorded above.
The [cross-donor audit](docs/DONOR-COMPARISON.md) now distinguishes reusable
SA2B/gcn-recomp services from title-specific hooks and unsupported assumptions.

Latest measured work: copy-cache candidate 071 reaches 26.562 actual updates/sec
at 28.0% system busy, still with audio underruns. A fresh unmodified donor run
072 reaches 61.737 at 25.6% busy in the same beach area and nearly the same
position; remaining workload/target differences preclude an exact percentage
claim. Neither the completed-XFB VI experiment nor verified GPU-copy reuse has
established a performance benefit. Full VI barriers remain the build default.
The earlier ABI 6 GPU checks pass ordered copy/PE effects,
current EFB peeks, band clears, CPU overwrites and an incompatible texture view.
The verified cache records 4,749 hits/2,336 invalidations on bounded gameplay;
counts alone do not qualify its speed or broader correctness.

The next CPU candidate moves actual linked REL operands into separate native
tables prepared only after full live-section verification. They refresh on
invalidation/rebinding and reject failed preparation. A Clang probe with live
placement bias confirms intermediate PC/register stores disappear when operand
reads no longer potentially alias the fixed CPU. GCC/Clang compiled contracts
cover live/table operands and fixed/portable MEM1; the loader callback regression
and all 13 boundary checks pass. The full 415-REL rebuild and bounded gameplay
comparison are complete as recorded above; performance benefit remains open.

Native save/reload now passes a bounded check in runs 074--075: actual save
menu/confirmation, changed raw-card data with valid directory/BAT/file chains,
fresh-process updated timestamp, file load and SI movement. Original cards
stay unchanged. It uses the preserved CPU module during compilation and must
be rechecked on the final performance candidate; speed/audio/endurance are open.

Latest completed comparison: runs 061--064 alternate previous/new REL calls
on the same integrated worker/cache-visible host. Actual gameplay measures
29.346--31.710 updates/sec with 17.4--24.2% system busy, versus the comparable
donor's 48.229. The complete 415-REL native-call build works, including the
return-PC/guest-stack continuation fix, but these runs do not establish a
decisive call-path speed gain. All retain zero CPU/DSP interpreter execution,
native misses and unsupported operations. Audio underruns and the 39/sec,
endurance, save/reload and provider-substitution acceptance gates remain open.
Next priority: measure forced GPU drains and adapt cooperating donor
submission/presentation ownership where that removes actual serialization.
See [the ranked systems burndown](docs/PERFORMANCE-BURNDOWN.md).
The paragraphs below retain earlier measurements and development history.

Latest worker candidate: a cooperating native FIFO translator is implemented,
using the pinned RecompCore handoff design and ordered machine-thread GPU
memory/PE effects. Build-time `--gx-worker threaded|synchronous` selects it;
threaded builds default to actual-content hashing. Thirteen Clang/MSVC boundary
checks pass; worker and atomic GPU-publication tests also pass on MinGW GCC.
Actual native boot-to-Outset run 053 measured 29.719 game updates/sec at 20.1%
system busy, versus synchronous 051's 24.886 at 18.1%. This bounded improvement
is not a sustained full-speed/audio/headroom pass: 112 underrun requests remain
in the 25.472-second interval. CPU/DSP interpreter and native-miss counts stay
zero. A new donor comparison reaches 48.229 at 22.3% system busy.
The prior synchronous host
with restored guarded REL-to-DOL direct calls measured 24.886 updates/sec;
the previous module then measured 23.899 under higher recorded system load.
Neither establishes an isolated direct-call gain or normal-speed/audio pass.
The RAM write-watch candidate preserves three checked framebuffer captures
exactly, but has not demonstrated a speed benefit and is not the default.
An optional donor-style cache-flush/device-write texture provider now records
real native DCBST/DCBF publication with atomic page generations. Run 058 records
2,499,924 generation hits and 7,048 hashes, reaches the same beach route and
retains zero native misses/fallback. Its 23.710 updates/sec at 58.2% system busy
cannot establish a speed gain. EFB-shadow invalidation still compares actual
MEM1 bytes. It is not the default. The full 415-REL build of guarded relocated
native calls/local continuations completed; its latest comparison is above.

Current direction, 2026-10-24: replace the slow integration with the cooperating
BlueWake/RecompCore machine stack and add real firmware boot there. The old
integrated Wind Waker route still measures 14.23 game updates/sec and fails
normal speed. The complete Clang native firmware build now executes real reset,
BS1 and stage two with native GX/Aurora and DSP HLE. Actual framebuffer captures
show the BIOS menu and controller-driven Calendar transition. FIFO wrap masking
and DVD RequestError state encoding defects found during boot are fixed and
have focused regression checks. CPU interpreter/miss/unsupported counters stay
zero on that bounded route. Paced audio, pristine visuals and gameplay
performance remain unqualified. See
[the current integration record](docs/RECOMPCORE-SYSTEM.md).
The same module-owned CPU/MEM1 now executes real reset through the retail
apploader, DOL OS setup and guest-installed physical exception handlers. The
complete donor REL adaptation now builds all 415 modules. Run 038 executes 80
guest seconds through the animated Wind Waker title and verifies 18 actually
loaded RELs, with zero CPU/DSP interpreter execution, native misses or unsupported
instructions/I/O. Scripted inputs did not leave the title; controllable gameplay
on this new stack remains unproven. Its final title-only interval measures 28.05
updates/sec and cannot be compared directly with the old gameplay benchmark.
Audio still underruns. The SI integration replaces the partial donor device
with the functioning LLE device. Run 039 now reaches Outset through real inputs
and the copied card save; captures show Link moving from dock to beach. It binds
70 live REL sections and retains zero CPU/DSP interpreter execution, native
misses or unsupported instructions/I/O. The final gameplay interval is still
only 14.824 updates/sec (26.781 wall seconds, 1,148 audio underruns); this is a
performance failure. Later host profiles and donor measurements are below.
Focused GCC/Clang checks pass. Native raw-card backing and actual EXI
program/DMA/reopen tests work; game save/reload is not yet qualified.

The host now enables the donor SDK matrix/vector/J3D/skin providers behind
whole-executable code checks, with original native guest bodies selected by
`recompcore_build.py --sdk lle`. The donor v3 inline-boundary protocol is
restricted to verified contiguous main code, revoked on invalidation, and
disabled when an observer is changed. Eight boundary checks pass under GCC
and Clang. Real boots/gameplay exercise millions of successful SDK operations
with zero CPU/DSP interpreter execution or native misses. New-source LLE and
broader mixed-provider gameplay qualification remain incomplete.

Bounded beach benchmarks: SDK+inline candidate 044 reaches 19.946 updates/sec
(50.9% system CPU busy, 45.04 process CPU ms/update); optional title geometry
candidate 046 reaches 20.494 (49.7%, 42.19 ms/update). Both fail normal speed
and audio delivery. An unmodified BlueWake comparison with the same save
payload and almost the same beach position reaches 36.993 updates/sec
(72.2%, 34.58 ms/update). These are recorded runs, not a controlled percentage
gain or headroom qualification. Kernel profiling was denied by Windows policy;
a sampler limited to our child process and a generated module link map identify
remaining collision/geometry and GX submission work. GPU texture generation
epochs are not yet connected, so this stack still hashes live texture memory.
See the integration record for evidence and source identities.
The earlier results below describe the retained previous pipeline.

Tracked centrally as `beads-dvy.1.1`, under `beads-dvy.1` / GameCube `beads-dvy`.
This file distinguishes actual local evidence from intended capability.

Wind Waker integration now reaches the rendered title / PRESS START screen
through real reset/IPL/apploader/native DOL/REL, with zero CPU interpreter
instructions and native misses through field 2400. DSP remains LLE in this
bring-up route. Shared DSP/GPU fixes pass 56/56 ROM-free checks, actual GPU
contracts and an exact five-menu BIOS framebuffer/PCM regression. Gameplay,
game speed and saves remain unqualified. See [boot evidence](docs/WIND-WAKER-BOOT.md).

Owner checkpoint, 2026-10-24: defer the remaining BIOS audio/frame-time problem,
file it on GitHub, and proceed with a fresh private `windwakerrecomp` title
repository. Use the matching Wind Waker decompilation as annotations, following
the SMW structural-metadata workflow. This does not mark the BIOS gate passed.
See [the deferred issue record](docs/BIOS-TIMING-FOLLOWUP.md).

The BIOS audio gate still FAILS. Native text/GX submission, matrix operations,
RGBA blending and the firmware's vector animation curve reduce repeated guest
instruction work. Fixed-field `bios-curve107-h-h-h` matches all five baseline53
framebuffer captures and the complete 30-second PCM byte-for-byte, with
565,804,809 native DSP instructions and zero CPU/DSP fallback or misses.
This is correctness evidence, not sustained delivery qualification.

Paced `bios-runtime102` reaches 59.916 VI Hz for 30 seconds on the cube with
zero underruns. Options reaches 60.070 Hz over 10.2 seconds but a temporary
slowdown still causes eight underruns; the whole route has seven presentation
gaps over 25 ms. More CPU headroom is needed. Broader generated-shard LTO
(`bios-ipl-lto104`) regresses to 42.571 Hz / 555 interval underruns on Options
and is reverted. Ordinary O2 generated objects and small-runtime LTO remain.
The later `bios-matrix111` run holds all four non-card menus at normal guest
speed with zero underruns for 30 seconds each. Full card stays clean through
122 seconds, then reaches 18 underruns by 142.36 seconds, averaging 59.864 VI
Hz and 13.95 ms CPU/field. The whole route records 27 gaps over 25 ms, maximum
33.804 ms, so it fails the full delivery gate. No memory leak has been shown.
Priority diagnostic112 observes main/base priority 17 in all 165 samples;
the suspected MMCSS quota effect was not established and no policy changed.

Host contention also affects earlier evidence: `bios-menus90` ran while
another game used 75% of the 3080Ti. Vulkan91 and low-power-adapter92 both
failed delivery; neither is the default. The other game was absent in two
post96 observations, and later Options failures remain. No other application's
process or configuration was changed. The default remains D3D12 with the
high-performance adapter preference. Explicit low-power selection is only a
per-process diagnostic.

Earlier measurements:
`bios-stall82` passes the cube for30s:59.924 VI Hz,8.96ms CPU/field,zero audio
underruns and no presentation gaps over25ms. Full card90s still fails:
59.188 VI Hz,13.95ms CPU/field,265 underruns and56 gaps over25ms. The largest
486.57ms gap includes only0.44ms graphics readback; additional CPU work and
host scheduling still need attribution. All CPU/DSP native journals are complete
with zero interpreter execution or misses. No sustained audio fix is claimed.

Visible/audible owner QA reached the full
formatted card manager, a heavier workload than the automated format prompt.
`bios-visible77` measured 41.39 VI Hz and 6,542 underruns over 120 seconds there;
the root cube passed its 30-second interval at 59.95 Hz with zero underruns.
Native glyph/quad work reduced main-thread card cost from 21.15 to 17.11
ms/field (`bios-font79`), but 50.07 Hz / 3,284 underruns over 90 seconds still
fails. Additional native GX setup passed firmware oracles; `bios-gx-sdk80`
also fails at 47.24 Hz / 1,397 underruns over 30 seconds. Host contention varies;
these runs do not isolate its contribution. All three have complete journals
with zero CPU/DSP interpreter execution or native misses. Short hidden prompt
run71 had zero underruns over90s, but retained75 failed again over300s; no
sustained fix is claimed. The process-local Windows power-policy A/B76 did not
improve the failure and no production policy override was adopted.

The current ROM-free suite passes 56/56 checks (8.53s), including optional history
availability and continuing execution/framebuffer counters with history disabled.
Current native text/GX firmware tests pass2,240 glyph cases,16 encoding getters,
1,024 quad submissions,4,096 TEV orders,2,048 texture loads and2,048 SU batches
against actual supplied firmware, including live-code mutation rejection.
Another512 single-line layout cases match exact outputs/ABI; its HLE timing
estimate differs by at most99 guest cycles in that oracle. Another4,100
multiline/wrapped/line-cap cases match exact outputs/ABI (largest timing estimate
difference2,640 cycles,about5.4us). Native cached glyph placement and common
GXBegin each pass2,048 exact geometry/stack/FIFO/flags/cycle cases. Unsupported
inputs retain original static firmware execution.
Additional firmware math checks pass 8,000 exact rotation/translation cases
and 2,000 each rotation-only, scale, inverse-transpose, RGBA and animation-curve
cases, including caller ABI, cycle cost, supported aliases and changed-code
rejection. Full route107 passes exact captures/PCM after these changes. Current
mixed-provider regressions and sustained pacing qualification remain pending.
Graphics fidelity differences remain open.
Neither the pristine BIOS gate nor the broader goal is complete.

## Active integrated-runtime work, 2026-10-23

Immediate owner priority: finish a pristine BIOS implementation first. Validate
real reset/IPL boot, full guest speed, no frame drops or rendering artifacts,
responsive input and sustained audio. Wind Waker work is deferred until BIOS
acceptance passes. Both LLE correctness and HLE performance implementations
are required behind interchangeable caller contracts; current runtime and donor
APIs are replaceable, with no inherited compatibility requirement.

Owner-authorized development workflow: machine builds/runs now default to
native-first execution with interpreter fallback, durable content-based miss
capture and session summaries. `--strict` selects a separate retained executable
and build receipt that stops before interpreting a miss. Final acceptance still
requires zero fallback; development fallback is not a speed or correctness pass.
Native DSP AOT is now implemented under `beads-dvy.1.2` as current BIOS work.
The machine-native CLI now selects AOT by default; `--dsp lle` retains the
functioning interpreter floor. Rebuilding/qualifying the ordinary default
artifact with the latest audio work is still pending.
See [DSP-AOT.md](docs/DSP-AOT.md) for reproducible generation and checked scope.

The optimized BIOS is the CLI default. Independent build-time graphics,
firmware and clock provider groups preserve HLE internals and permit mixed
compositions. All eight strict CPU configurations complete a fixed-field
five-screen BIOS route with zero interpreter/native misses. Firmware and clock
substitution gives exact captures and PCM; graphics differs visibly and its
visual equivalence remains open. Actual compiled identities and separate build
receipts prevent a request from silently selecting another composition.
See [BIOS-SERVICES.md](docs/BIOS-SERVICES.md).

The real DSP AOT BIOS route executes 565,765,101 native DSP instructions with
zero CPU/DSP fallback or misses. Its five captures and captured 30-second PCM
are byte-identical to the interpreter run. Public synthetic native execution
and exhaustive decoder checks pass. This is bounded correctness evidence.
Paced `bios-aot-delivery49` passes its 20-second cube interval at 59.96 VI Hz
with zero underruns/drops or presentation intervals over 25 ms. The card
interval still FAILS at 46.82 Hz with 947 underruns. Pristine BIOS acceptance
remains incomplete. No game work was performed for this service-composition
and DSP implementation.

Final service/AOT regression: `bios-contract-aot51-*` completes all eight mixed
compositions with zero CPU/DSP fallback or misses (565–579 million native DSP
instructions each), exact firmware/clock frame/PCM comparisons and the same
open graphics differences. Fixed an actual mixed-build defect where clock
observation barriers were tied to the graphics provider. The current ROM-free
suite passes 52/52 checks (latest 4.70 seconds); this supersedes the historical test
counts below.

The ordinary no-profile CLI build is rebuilt and `bios-default52` completes all
five screens with zero CPU interpreter execution/misses. Its frames and PCM
match the strict AOT matrix baseline exactly. BIOS exception-vector generation
now uses a separate BIOS-only directory, excluding an older cached title-vector
module from preparation and linkage. The native GPU library remains byte-identical.
`bios-aot-isolated53-h-h-h` verifies the isolated BIOS-only strict CPU/DSP AOT
build: 565,765,101 native DSP instructions, zero CPU/DSP fallback or misses,
and exact five-screen/PCM agreement with the ordinary default.

The ROM-free suite passes 47/47 checks. The shared production dispatch policy
is exercised with a synthetic native -> missing instruction -> native route:
development retires the missing instruction and resumes native execution;
strict records the same miss with zero interpreted instructions. Repeated
misses deduplicate, changed code at the same PC produces a new verified page
capture, and incomplete journals cannot establish zero fallback. Integrated
`bios-native-fallback37` reaches actual cube/card frames with advancing CPU,
VI and XFB counters; `bios-native-strict38` reaches the actual cube menu.
Both report zero CPU interpreter instructions/native misses on those routes.
Final capture-start record checks (`dev-final39` / `strict-final40`) also exit
cleanly with complete zero-count journals. No BIOS performance pass is claimed;
the six-second card interval in fallback37 still underruns (210 additional).

Further development coverage (`bios-menu-coverage41`) traverses Options settings,
the Sound selector, Calendar date/time settings and the Memory Card format prompt
in one real-reset run. Actual frames and CPU/VI/XFB observations are retained,
with a field-counted input recipe. The complete 180-second journal reports zero
CPU interpreter instructions and native misses. No settings edits or card format
were performed. This does not establish every BIOS route, persistence, pristine
visuals or full speed. A normal-cache card-screen host sample is retained for
cost attribution; its suspension overhead makes it unsuitable as pacing evidence.

BIOS work now reaches the actual menu through our integrated retail-GX/Aurora
service with zero interpreter instructions and zero unresolved native misses.
Fixed DLL dependency loading, FIFO trace saturation, the IPL's two raster
origins, EFB partial clears, VI-only composed presentation and valid two-row
texture matrices. Actual GPU tests cover these exercised contracts. The dark
cube face was a rejected texture-matrix defect; filled glass now renders.
See [docs/BIOS.md](docs/BIOS.md) for the implementation boundaries.

**BIOS speed/visual/audio acceptance is still incomplete.** Earlier paced
cube-menu runs measured roughly 26–53 VI fields/sec with underruns. GPU
readback polling was a major cost; CPU saturation and Below Normal launch
priority also caused stalls. Those are failures, not handoff evidence.
Instruction-derived timing exposes a hot firmware event wait (69% of dispatches
in a 30-second census). A build-selected native wait now passes a differential
instruction test and runs in the integrated BIOS, but still fails sustained
speed/audio qualification. `bios-native-idle16` measured 35.3 fields/sec with
competing host work; an Above Normal experiment did not resolve it. Host load
has not been isolated as the cause. The adapter's per-band staging flush and
full-EFB readback were major costs.
ROM-free Windows checks pass 41/41 (39.17s under competing host load).

Combined cropped GPU copies and recorded partial clears now pass actual GPU
contracts on D3D12 and Vulkan, with GPU validation/robustness enabled. The
initial resize/attachment bug was fixed. The three-minute D3D12
`bios-native-batched19` still FAILS: 55.7 VI fields/sec overall, 2,647 audio
underruns, and visible timing gaps even where late mean cadence reaches 60Hz.
Unpaced Vulkan `bios-native-vulkan21` reaches only 58Hz on the steady menu;
it does not solve the gate. Windows auto therefore remains D3D12. A bounded
native FIFO batch and corrected sub-two-millisecond pacing wait now pass the
42/42 ROM-free suite (10.88s). `bios-native-fifo23` improves unpaced steady
menu throughput to 63.9Hz. `bios-native-paced24` measures 59.93Hz in a 32-second
cube-menu interval with zero device underruns/drops/waits, but opening Memory
Card drops to 36.3Hz and underruns. This remains a FAILED BIOS gate. The
card-screen profile identifies substantial matrix-copy/concatenation cost
through paired-single helpers; native SDK service replacements are next.
No pristine-BIOS handoff is claimed.

Native matrix copy/concatenation services now pass the caller-contract check
and 4,000 actual-firmware instruction-oracle cases (copy exact; largest tested
concatenation difference 0.0000191). They do not establish a speed pass:
`bios-native-math26` still measures only 32Hz on the card prompt and underruns.
A 1,024-cycle generated-loop experiment (`quantum27`) also fails at 29Hz.
The native build now batches device servicing across short CPU blocks with
MMIO ordering barriers. Its cycle-conservation/reentrant-flush check passes;
`bios-native-scheduler28` boots and preserves the actual card prompt, zero CPU
interpreter/miss counters, and retires all 45,729,182,865 queued device core
cycles with zero pending debt. It still FAILS at 36.9Hz with audio underruns.
Diagnostic host sampling (`sample29`/`sample30`, not pacing evidence) resolves
GPU-service PDB symbols and finds repeated XXH3 texture-content hashing at
8.8% of main-thread samples. The donor supports texture dirty epochs, but this
adapter has no observer yet. A coherent CPU/DMA write-notification interface
is needed before enabling that cache path. Generated RAM stores are inline,
so instrumenting bus functions alone would miss texture writes. Instruction
visibility is separate: the existing `icbi` path invalidates native code.
The earlier suspicion that every raw store needed immediate code invalidation
was not established as a defect. Native Windows write-watch now passes raw
store, block-copy, alias and crossing-page epoch checks; its GPU integration
passes actual cache-reuse, CPU texture rewrite and unavailable-provider checks.
The portable path continues to hash actual bytes. The ROM-free suite passes
45/45 checks (latest 3.41s; earlier 13.28s). Additional actual GPU checks pass CPU rewrites over
EFB-copy shadows, with both tracked and unavailable epochs. A rebuild of the
current LLE source (`bios-lle-epoch33`, instruction-derived timing) reaches the actual
cube menu and advances 1,180 VI fields / 3,487 XFB publications, with zero CPU
interpreter instructions and native misses. This is a functioning-floor check,
not a speed or matched-frame visual comparison. `bios-native-epochs31` reports
2,491,973 generation hits
and only 29 content hashes, but still FAILS: its menu interval averages 60.09
VI fields/sec with no new audio underruns yet has a 53.8ms presentation gap;
the card interval reaches only 29.93Hz, with 2,075 new underruns, 33.42ms mean
frame time and a 149ms gap. Both intervals retain zero CPU interpreter
instructions and native misses. Actual menu/card framebuffer captures and
frame analysis are retained. A separate diagnostic run (`cache-sample32`)
enables full texture verification and reports no stale-cache detections on
this bounded route; its sampling/hashing overhead is not speed evidence.
The native build now fixes synchronous DSP/device execution, so the old
experimental DSP-thread setting cannot introduce a concurrent writer during
a service entry. `bios-native-sync35` verifies that selection with the old
setting requested, actual menu/card captures, zero CPU interpreter/miss
counters and no stale-texture reports. The BIOS-only native link omits the
unused large title DOL/REL objects. `epoch-only34` still fails at 42.3Hz on
the card screen, with 1,102 new underruns in 20 seconds. Query-boundary Windows
thread CPU-time diagnostics in `hosttime36` measure 30.5Hz and 2,046 new
underruns in 30 seconds; the main thread consumes 29.6ms CPU per field (90.3%
of wall time). Waiting/preemption alone cannot explain the failure. These
measurements require attribution in the current cached build before choosing
the next optimization; they do not identify the CPU compiler as the sole cost.

The owner rejected a separate donor demo as a handoff. The active acceptance
target is smooth BIOS and Wind Waker under the integrated machine, with native
CPU execution, functional native saves and measured sustained cadence/audio.
That target remains **incomplete**. The old comparison route does not close it.

The current implementation adds a proper disc-derived REL catalog and
relocatable native instruction bodies. The actual guest OSModuleInfo list owns
placement and relocation; native binding validates live immutable instruction
bits and executes the patched operands without an interpreter. Synthetic native
code matches the ISA reference for arithmetic, loads/stores, branches and FPU
exception addresses at different placements. Binding tests cover relocation,
reload, changed-code rejection and invalid guest metadata. Eight actual loaded
REL sections from the strict boot failure match the new masked identities,
including `d_a_tsubo` at `0x80F091B4`. All 415 original-disc modules are generated;
the full optimized strict machine build completed. Real REL execution
and title/gameplay acceptance are not yet established by these tests.

The compiler's ordinary output remains byte-identical across all 631 IPL and
825 DOL C/header files after adding relocation support. Parser checks reject malformed REL and
Yaz0 input. The build now selects the RELEASE generated-code profile and DSP
LTO, replacing the prior development settings; no speedup is claimed yet.

`machine-native` is the developing integrated graphics build. It adapts the
pinned donor's retail FIFO frontend and Aurora/GXCore into a service library,
without the BlueWake executable, title startup or CPU runtime. The existing
machine retains reset, firmware, CPU, RAM, FIFO DMA, interrupts, VI, disc,
persistence and DSP/audio. The library uses a fixed C ABI and synchronous
machine-owned resource callbacks. LLE GX remains available in the other builds.
The new library builds. An actual D3D12 retail FIFO check passes black/red
GPU copies and a blue quad into the machine-memory callback with an empty
shader cache. It verifies ordered copy destinations, PE completion after
memory copies, and RGBA8 AR/GB tile planes with preserved stride padding.
Malformed display lists are rejected; shutdown/unload completes. These checks
caught host GXInit overwriting guest clear, asynchronous fallback shaders
dropping first draws, and premature trace-based PE completion. Native texture
copy encoding now covers the donor's color/channel/depth layouts; actual depth
and other format routes still require qualification. Integrated BIOS/game boot
remains unqualified for speed and gameplay. The ROM-free Windows suite passes 41/41 checks,
including native REL generation/binding and tiled-copy edge cases.

## Local checks, 2026-10-23

| Check | Result | Evidence / limit |
|---|---|---|
| Fresh repository and source-only donor layout | Passed | Old source repositories preserved; exact donor pins retained |
| ROM-free compiler/device/bootstrap suite | Passed | Windows 36/36 (8.57s); Linux 36/36 (13.03s), including guest-PC namespace, vector content verification and bounded silent PCM capture |
| Cold BS1 compilation without old generated source | Passed | Recompiled only supplied firmware's BS1 body |
| Actual reset/BS1 EXI DMA vs offline descramble | Passed | Both CRC32 `6C7F77B0`; byte comparison of `0x16FFE0` bytes passed |
| Real stage-two execution installs syscall handler | Passed | Bootstrap interpreter ran actual loaded code; valid captured syscall vector |
| Real IPL cube/menu pixels and input | Passed, bounded | Actual screenshots and advancing CPU/XFB publications; DOWN rotates to card face, A opens actual card manager |
| Strict static Gekko IPL/menu/card route | Passed, bounded | Real reset through menu and actual card formatting: zero Gekko interpreter instructions and zero native misses; 386M+ dispatches observed |
| Separate reference host build/run | Passed, bounded | Current strict reference executable also reaches actual IPL menu; 102M+ dispatches and 1,200+ framebuffer generations, zero interpreter instructions/misses |
| Upstream Aurora display ABI/GPU/lifecycle | Passed, bounded | Actual Vulkan GPU black/white/red readback plus clean shutdown/unload; not a GX device HLE or game-performance claim |
| Aurora host on actual real-IPL route | Passed, bounded | Real XFBs submitted through the native ABI; menu input, 2,800+ actual host draws and clean shutdown |
| Native donor dependency/source identity | Passed | Pinned BlueWake/RecompCore/DolRecomp; generated composite digest verified by donor |
| Native Wind Waker comparison route | Passed, bounded | Rendered Outset Island, player movement and opening completion; 23,000 retraces, 151.828 seconds, unpaced and interpolation off; audio/endurance remain unqualified |
| Card formatting and restart persistence | Passed, bounded | Actual guest reports formatted; 16MiB image validates with zero entries; cold restart opens it with 2,043 blocks free and zero Gekko fallback |
| Real IPL/DI/apploader/title transition | Passed in coverage build | Real retail apploader reaches native DOL entry `0x80003140` after live-byte verification; actual Wind Waker title screenshot, with visible renderer defects |
| Strict native BIOS/apploader/DOL entry | Passed prefix | Real retail boot activates native DOL entry with zero interpreter instructions; guest-installed IPL/title handlers and boot callbacks use content-verified native code |
| Strict native Wind Waker title route | Failed gate | Expanded modules still stop at uncompiled REL code `0x80F091B4`, before interpreter execution; complete REL binding/coverage remains open |
| Silent real-DSP PCM capture | Passed, bounded | Stereo s16, 32kHz, 960,000 frames; nonzero signal and valid WAV; speaker device disabled; fidelity unverified |
| Ten-minute Wind Waker graphics/audio/save route | Unverified | Requires rendered gameplay and persistence evidence |
| Independent Dolphin/pureikyubu comparison | Unverified | Shared source ancestry must be disclosed |
| Linux ROM-free compiler/device tests | Passed | GCC portable build and 36/36 CTest checks, 13.03 seconds |
| Linux full IPL host | Unverified | Imported reference host still has Windows-specific execution/diagnostic code |

## Architecture clarification

The owner's latest instruction fixes the primary direction: native/static CPU,
real BIOS/reset boot, upstream Aurora preferred, and HLE opt-in at build time.
BlueWake is now named `windwaker-comparison`; it is retained as a separate
comparison/donor build, not as the machine architecture. The additional
`bios-aurora` target uses that same native firmware/device execution with an
upstream-Aurora display/input adapter at a fixed C ABI. It does not yet claim
whole-GX HLE or a performance improvement. Its display/input boundary has been
qualified on the exercised IPL route; whole-game replacement contracts remain
open. The current CPU emitter is the salvaged DolRecomp component, not a newly
implemented compiler or an adopted ModernGekko runtime.

Evidence directories under the work root include `sessions/aurora-static-menu2`
(strict menu, card format, PCM), `sessions/aurora-card-reload` (cold card reload,
then the expected strict apploader stop), `sessions/aurora-disc-discovery`
(explicit coverage BIOS-to-title route), and `sessions/donor-rendered2`
(actual donor Outset captures and logs). The donor writes PPM data even when
given a `.png` filename; the `*-view.png` files are verified format conversions.

Bulk build/evidence root for this session:
`G:/Temp/Codex/gcnllr`. The reference logs are in `reference/logs`; native
builder logs are in `native/logs`. Generated firmware and game artifacts are
private and are not committed.

No source was published, no upstream message was sent, and no release artifact
was distributed. This is not an exhaustive hardware or full-game acceptance
claim. The unavailable additional sonsegajp siblings remain an unverified donor
lead rather than implemented multi-title support.
