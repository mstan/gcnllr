# BIOS load results, 2026-10-27

# First-class Aurora adoption466–469

Owner-directed change: use direct Aurora by default and delegate broad visual
and audio checks to the owner. Native translation excludes the packet frontend
and GXCore state/vertex preparation, while keeping GPU copy/presentation kernels.
The CMake, machine, service and title producers now select that direct path.
Focused GPU467 and33 title-workflow checks pass. Cold shader draw loss and
repeated TLUT-transfer side effects are fixed. This supersedes the unqualified
449/457 rendering results below.

Actual real-reset Memory Card A-B-B-A468,360 rendered guest fields per interval,
same CPU383, native DSP HLE audio enabled, normal clocks and shared reservation:

| Provider | VI fields/sec | Process CPU ms/field |
| --- | --- | --- |
| Packet461 A0 |45.807|22.786|
| Native Aurora466 B0 |60.626|17.144|
| Native Aurora466 B1 |62.772|16.927|
| Packet461 A1 |46.261|22.526|

Mean throughput46.034 ->61.699VIHz (+34.03%). Actual captured menu text and Link
icon are present. Zero CPU/DSP interpreter execution and native misses; source
cards unchanged. Raw draw counts identify different pipeline stages and cannot
be compared as an equal draw-work counter. The77.9VIHz headroom target is open.

Owner handoff469 runs a normal window with real WASAPI audio, physical controls
restored and a disposable card copy. Its initial five-second paced observation
measures60.008VIHz with zero new underrun requests or dropped frames. This brief
sample does not establish endurance or steady-state audio acceptance. Owner
feedback: "Looks and sounds right" and "This is flawless." This passes broad
visual/audio review. Persistence and current mixed-LLE substitutions remain pending.
Wind Waker is parked; native texture-copy integration remains missing.

Raw evidence and binary/source identities:
`G:/Temp/Codex/gcnllr/diagnostics/services356-critical-path/pipeline-468-results.json`,
`interleaved468/controller.json`, `fixture467-aurora/native-services/contract-test/result.json`;
frozen host `recompcore-system/bios-native-aurora466-host/native-build.json`;
owner session `sessions/bios-owner-aurora469/handoff.json` and `observations.json`.
All paths relative to the existing private work root where not absolute.


## Native preparation474 and CPU call adoption

Native vertex layout471(reference)/472(planned) passes portable and real-GPU473
checks. Card474 means54.756 ->55.315VIHz with mixed pair directions: neutral/
inconclusive, not a proven win. ProcessCPU is lower in both pairs. All three
matched actual framebuffer captures are byte-identical. Raw samples/identities:
`pipeline-474-results.json`, `interleaved474`.

CPU476 completes real reset/Card478 through common host477. It executes
89,196,384 approved native call edges with zero CPU/DSP interpreter/misses and
three byte-identical actual framebuffer checkpoints. A CPU383 measures75.298/
70.671 versus B CPU47675.298/72.000VIHz; process CPU cost is mixed. This is
neutral/inconclusive, not a proven speedup or default promotion. Higher absolute
rates than474 reflect different recorded machine conditions. The later source
guard for interposed host callbacks passes compiled contracts but is not in
the measured476 binary. Raw: `pipeline-478-results.json`, `interleaved478`.

## Whole native sampler483: correct on fixtures, no demonstrated speed gain

`--firmware-sampler native` replaces whole BIOS GXInitTexObjLOD instruction
replay with Aurora-derived native field computation and batched memory outputs.
It retains the code-qualified entry, full operation budget, required outputs,
caller continuation and original native replay/AOT alternative. It does not
replace the CPU with an interpreter or import game addresses.

Oracle486 compares55 sampler cases against original AOT CPU361: all CPU state,
full24-MiB RAM, FIFO and charged cycles match. Cases cover clamps, fractional
inputs, filters/flags, reserved bits and side-effect-free short-budget rejection.
The full existing GX oracle reports65 accepted cases and three unchanged
conservative declines across68 cases. This exact fixture comparison is useful
evidence, not a requirement for future HLE to reproduce unobserved scratch work.

Rendered real-reset Card484 retains normal guest clocks, original CPU383,
native DSP HLE, the same direct Aurora renderer and360 fields per interval:

| Provider | VI fields/sec | Process CPU ms/field |
| --- | ---: | ---: |
| Reference480 A0 |48.814|20.269|
| Native483 B0 |48.714|20.616|
| Native483 B1 |49.758|19.878|
| Reference480 A1 |50.862|20.486|

Mean49.838 ->49.236VIHz (-1.21%); throughput is slightly lower both pairs and
CPU cost is mixed under recorded variable load. No performance win is
established. The candidate stays experimental; default remains `reference`.
All three actual framebuffer checkpoints match byte-for-byte, source cards
are unchanged,670,481 native sampler calls execute, and interpreter/miss counts
remain zero. Unpaced audio counters do not establish paced delivery quality.

Raw evidence: `pipeline-484-results.json`, `interleaved484/controller.json`,
`oracle486/result.json` and `oracle486/oracle.log`; frozen host receipts in
`recompcore-system/bios-native-sampler480-reference-host` and
`recompcore-system/bios-native-sampler483-native-host` under the private work root.
This historical run predates the owner's capacity-based target pool requirement;
its gate files are unchanged. Subsequent measurements use `benchmark_hosts.py`
with declared CPU/GPU/RAM/storage budgets and keep each matched pair on one host.

## 2026-10-28: complete Aurora retail stack and native geometry ownership

Profile428 (254 unwound samples) retains171 native-firmware-inclusive and79
native-graphics-advance-inclusive samples;65 include frontend flush. Those
overlap and are not pure dispatch overhead. This selected a complete native
command/render pipeline replacement, build-selected as `--render-pipeline retail`.

Early432/435 ran the raw donor texture path without an effective native object
cache and timed out before Card. Profile436 attributes102/132 main-thread
samples to new texture allocation/conversion/upload. Our first cache adapter
compiled without replacing the prior adapted GX archive source; CMake now
composes and replaces that actual source, preserving its shutdown fix.
438 reaches real600/612 promptly but clips raster bands and aborts. Actual
capture439 and native CDB stack441 retain those failures. Native draw-uniform
staging exhausted its mapped segment; the original GXCore path already supplied
segmentation.445 adds that handling, existing wrapped-raster mapping and
writer-qualified resource/array identities.

Rendered Card446 holds the shared reservation and completes the same real
route with CPU383, owned layout426 and native DSP audio on both sides:

| Pair | Packet444 VIHz | Direct445 VIHz | Packet/direct CPU ms per field |
| --- | ---: | ---: | --- |
| A then B | 47.406 | 27.011 | 21.571 /44.314 |
| B then A | 46.077 | 24.641 | 23.047 /47.613 |

Both native CPU/DSP interpreter and miss counts are zero, source cards unchanged,
and actual guest cycles/PCM advance. Main-menu raster is visually complete;
Card icon/palette fidelity is unqualified. The candidate loses both pairs and
is not adopted. It executes5479920 raw draws per360 fields while the existing
path emits about186700 fused/prepared plans; those counters describe different
stages. Whole-boot native identities report76916117 queries/76914275 reuse
(arrays and textures),19568754 epoch queries. Reuse alone did not remove the
millions of per-primitive operations.

The next coherent provider448 batches compatible indexed/direct geometry,
unions array spans and owns resource preparation/upload/binding once within the
FIFO entry. Required state/copy/PE/memory-return boundaries retire it. Test449
is running; no performance or correctness claim yet. Default stays `packet`.

Raw results, load samples, exact identities/captures and failure links:
private `services356-critical-path/pipeline-450-results.json`, `interleaved446`,
`profile436` and `sessions/crash441-native-retail/crash-stack.txt` under the
work root. No firmware, guest code, saves or private captures are committed.

## 2026-10-28: larger call groups rejected; native layout ownership still partial

Card417 compares entry-only GX412 with complete groups408: A32.31/35.34 versus
B28.98/30.12 VIHz. The candidate loses both pairs. Two-helper subset418 gives
A33.06/32.36 versus B32.00/33.06, mixed/neutral. Both retain original rendering,
CPU383 and native DSP audio; neither is promoted. These diagnostics ran beside
known compilation, without displacing its shared reservation. Raw identities,
load samples and counters: private `pipeline-420-results.json`.

Card-only admission419 finds layout70560 attempts,20191 deadline declines and
50369 completions. This selected a wider native semantic-operation boundary.
`--firmware-timing bounded` admits an operation of at most32768cycles while the
current event window is live, charges its entire actual guest cost and runs due
device work after return. Strict admission and original AOT remain available.

Timing-only423 gives A42.75/44.92 versus B44.31/50.86 VIHz, with mean recorded
busy A85.00/76.89% versus B83.40/70.71%. Both pairs favor B, but B also receives
less competing load. Maximum reported event lateness is14687 guest cycles
(about30microseconds). More complete layout calls replace inner glyph/encoding
calls. This is neither isolated headroom nor audio qualification.

Package426 adds one-call input/code preparation and batched layout publication.
Focused fixtures420/424 check full cycle retirement, already-due rejection,
maintained layout outputs/CPU/cost, reservation intersection, scoped plan
invalidation and output-only ownership preparation. These are bounded tests.

Matched Card427 holds the shared benchmark reservation; no CPU-busy cutoff:

| Pair | Strict425 VIHz | Bounded/owned426 VIHz | Strict/candidate CPU ms per field |
| --- | ---: | ---: | --- |
| A then B | 37.586 | 38.789 | 26.649 /25.825 |
| B then A | 36.923 | 38.208 | 27.517 /25.868 |

About3% throughput improvement is a partial result under competing load. It is
far below normal59.94VIHz and the77.9VIHz headroom target. Do not promote it or
qualify it through a long endurance campaign. Actual guest cycles, native DSP
PCM and draw/scanout progress are retained; CPU/DSP interpreter and miss counts
are zero and source cards unchanged. Unpaced dummy-device underruns/drops are
not paced-audio acceptance. Profile428 selects a larger remaining cost.

Raw ABBA receipts, samples, actual framebuffer captures and logs: private
`interleaved423`, `interleaved427`, sessions `load423-interleaved-*` and
`load427-interleaved-*` beneath `G:/Temp/Codex/gcnllr`. Source/binary snapshots
are in `timing421` and `plan425`; no firmware or generated code is committed.

## 2026-10-28: CPU-local SDK ownership and complete native call groups

397/398: local SDK boot succeeds after correcting the generated hook alias.
Matched360-field A-B-B-A Card intervals give A37.523/36.863 and
B36.112/36.746 VIHz; CPUms/field A26.085/26.345 and B26.562/25.911.
System load was100% throughout. No useful performance gain or headroom is
established. CPU/DSP interpreter and native-miss counters remain zero and
source cards unchanged. Raw machine-readable samples, source/binary identities,
settings and captures: `services356-critical-path/pipeline-399-results.json`
and `interleaved398` under the private work root.

408 implements complete native GX operations and their helper closures for
three previously always-declining entries. Original AOT and entry-only native
providers remain selectable. Oracle409 compares14 captured caller inputs to
the original AOT: registers, full MEM1, FIFO output and cycle charges match;
short-deadline rejection has no effects. The Card runtime gate410 is prepared,
not yet run. The separate admission diagnostic400 launched nothing because
another benchmark held the shared reservation. Retry411 is prepared.
This package has not yet received any game performance qualification.


## Native pipeline experiments 386/388: performance gate still open

These are rendered Card intervals of 360 real guest VI fields, with audio
emulation enabled, real reset/navigation and disposable source-card copies.
The 386 package moves whole GX operations into the AOT turn and stages memory
effects. The 388 package adds owner-page preparation and bulk FIFO ingress;
both retain the original renderer/fusion after the 379/381 sink experiment.

| Package/pair | Baseline VI Hz | Candidate VI Hz | Baseline/candidate mean host busy |
| --- | ---: | ---: | --- |
| 386 AB | 38.144 | 39.383 | 100.00% / 90.19% |
| 386 BA | 46.735 | 52.601 | 71.46% / 34.24% |
| 388 AB | 50.633 | 49.655 | 41.77% / 43.74% |
| 388 BA | 61.941 | 53.828 | 53.52% / 56.06% |

The apparent 386 gains are load-confounded. The later bundle does not show
a useful improvement, and no candidate meets the 1.30x throughput target.
None is promoted. These intervals do not qualify paced audio or endurance.
The shared source card remains unchanged; route-integrity checks completed.
Machine-readable samples, CPU costs, recorded loads, exact receipt arguments
and raw-result paths are in
`G:/Temp/Codex/gcnllr/diagnostics/services356-critical-path/pipeline-389-results.json`.

Following main-thread profile382, the next experiment is the complete pinned
donor combination of lean-memory/deadline and behaviour/return-range CPU
passes. The earlier tooling restriction kept these separate for measurement;
the donor explicitly supports this ordering. Combined389 is building and has
no performance or correctness claim yet.



## Card-only attribution correction and current memory experiment

The later MMIO census isolates fields1100–2000 on the actual Card page.
It records **zero VBEAM reads**,77706 MMIO reads total and zero histogram
overflow. The roughly20million beam reads below belong to startup clock
calibration, not steady Card execution. Treating them as the Card slowdown
was an attribution error. The N37 VI/SI native-read implementation passes
its differential device fixture, but its interleaved368 Card measurements
are mixed and do not establish a performance win. It is not promoted.

A10-second Card-only native sampling profile (654 samples) instead finds27
samples in dirty-epoch publication,21 in resident pending checks and20 in
memory preparation, alongside native BIOS execution and draw preparation.
These are sampled instruction pointers, not full call stacks; unknown runtime
copy routines cannot be assigned to a caller from this profile alone.

N38 tests one combined memory-service replacement: owner-thread epoch
allocation with atomic reader publication, plus whole-call HLE write
notifications coalesced before FIFO/bus observations and guest return. Actual
stores retain pre-write preparation, per-store journals and reservations.
The concurrent publisher and immediate-write provider remain buildable.
Unit contracts and the exact candidate's ordered GPU ownership fixture pass;
matched built Card performance remains under evaluation. No full-speed or
clean-audio claim follows from these checks.

Private evidence: `diagnostics/services356-critical-path/card371`,
`memory372` and `interleaved373` under the work root. Card-only histogram:
`card371/mmio-results.json`; sampling: `card371/profile.json`.

## Earlier whole-route overhead audit: VI/SI observations and FIFO plumbing

Existing1800-field reset/controller/Card route365A records20,365,963 video
services,19,584,847 domain observations,124,782,989 native chunk calls and
30,878,288 SDK calls. These are whole-route counts including startup.
`read_io` observes the clock, forces addressed-device observation, marks the
domain dirty even after a read, and recomputes the budget. Domain observation
services any cursor delta even when its deadline is not due. Thus a VI/SI
poll can rerun beam catch-up and deadline work between actual halfline events.
The independent scheduler spared unrelated devices but did not remove this
same-domain churn. Register/PC attribution and timed cost are still needed;
these counts alone do not prove the dominant bottleneck.

The native FIFO still fragments incoming bytes into32-byte gathers, writes
the guest RAM ring, copies it into a native batch and decodes that batch.
Route365A processes348MB of FIFO input, but no claim follows that bulk copy
bandwidth dominates; repeated small-fragment callbacks and bookkeeping are
more specific candidates. Latest native GX replay also retains instruction
costs, undo logs and per-store write callbacks, rather than consolidating the
whole producer/CP/renderer pipeline. CPU/DSP are already native.

Only370 card transactions and zero card file flushes occur in this route.
Seventeen GPU maps include debug/capture/final observations; earlier timed
steady-state intervals have no materializations. No evidence establishes a
full-MEM1 copy every frame. Reuse existing burndown items N11/N12/N18/N20,
N08/N04 rather than starting duplicate investigations. No runtime changed or
new gain measured during this audit. Private machine-readable evidence:
`diagnostics/services356-critical-path/remaining-overhead-audit.json`.

## Whole-function native GX experiment (N36), not promoted

The pinned BlueWake whole-function replay compiler is adapted to 14 verified
BIOS GX ranges and the BIOS chunk grid, without Wind Waker addresses. It keeps
registers local, batches FIFO bytes and conservatively returns to original AOT
code on unsupported paths or short deadlines. The optional build choice is
`--firmware-services native-gx` with a native CPU module; SDK/original remain.

An actual-input oracle executes the original precise AOT module and compares
registers, full 24MiB MEM1, FIFO and cycle charges. Eleven captured functions
match; three decline without effects. All short-deadline checks pass. Real
reset/controller routes retain zero CPU/DSP interpreter execution or native
misses. Four of five navigation captures match exactly, including Card at
field1100; the animated cube at field612 differs in a bounded region.

An initial integration yielded back to the machine too often and is
superseded. The corrected implementation resumes accelerated functions within
the same native turn and keeps deadline queries free of execution effects.
Nevertheless, its two interleaved Card comparisons do not show a qualified
win: control/candidate37.895/39.118 fields/s and51.202/48.504 fields/s;
process CPU26.215/26.345 and20.139/21.007 ms/field. Machine load varied heavily,
including sustained saturation. Treat these as mixed/inconclusive, not a gain.
Paced candidate Card36.09 fields/s and Options49.51 both underrun under100%
preflight load. The provider is experimental; no default or title pin changes.

Earlier N35 native RAM samples also failed to establish a gain. N05 native
block-budget/return dispatch gives modest or load-sensitive reductions, but
its paced Card54.85 fields/s still underruns while Options59.66 does not.
The next optimization must remove a larger demonstrated runtime cost; more
native coverage or successful compilation is not acceptance. Wind Waker stays
parked, and a smooth Card/audio playtest is still not ready.

Raw private records: `diagnostics/services356-critical-path/native-gx-results.json`,
`interleaved365/controller.json`, `replay364-paced-state.json`, exact build
receipts and `gx364-oracle.log`. Captured CPU/MEM1 inputs contain private BIOS
and card data and must remain outside Git.

## Card critical path: native CPU and completion providers (N33–N35)

The native-module profile samples417/973 leaves in BIOS CPU code and66 waiting
for render-worker completion polling. Remaining samples include SDK memory
effects and native GX plan/packet work. There is no sampled dominant idle/poll
loop. This intrusive profile identifies paths, not uninstrumented percentages.

Two SDK helpers used a2048-cycle admission bound for common25/34/81-cycle
paths. Read-only cost planning now matches the maintained native bodies.
Compiled contracts exercise exact-budget admission, unchanged rejected calls,
unsupported code/input and320 cost/effect combinations with checked/spans RAM.
Correcting admission alone did not produce a convincing Card throughput win.

The fixed BIOS AOT producer and normal title/module workflow accept
`--firmware-blocks reference|prepared|lean|lean-memory`. Lean uses the actual
pinned donor's prepaid copies; observations, slow paths and refunds remain.
Its two Card pairs reduce measured process CPU/field5.73/7.29%, with wall gains
0.98/9.35% under recorded variable machine load. Paced Card is43.78fields/s
and490 underrun requests; Options60.42fields/s and zero. This is useful native
work removal, not full-speed Card acceptance. Card-page captures match exactly;
the animated cube differs in a bounded region at one navigation checkpoint.

N34 adds independent build-time `--gx-completion physical|owned`. An initial
fully asynchronous prototype reduces completion-service time1.759ms/field to
0.0122ms, but has unqualified mixed-load throughput and still underruns on Card
(55.58fields/s,130 underrun requests in one paced sample). It is superseded:
the current owned provider acknowledges host encoding/submission and checks
terminal errors before retiring PE, without waiting for GPU execution. Actual
RAM/EFB/debug observations still wait for correct bytes; native VI uses queue
order and retained resources. Whole/sliced ownership and other optimizations
remain independent. Both current graphics binaries pass actual byte/padding,
early observation, replacement/overwrite, filter/clear, texture and mixed VI
checks. The memory/physical host has the exact same graphics binary as the
lean/physical host, so its contracts reuse that binary's evidence.

N35 applies the pinned donor's lean-memory and lean-deadline passes to the
native BIOS kernel. No behaviour-timing/coarsened-clock pass is selected.
The guarded gather header still observes GPU-owned RAM, aliases, journals and
reservations before access. Compiled generated-block refund/observation checks,
real pinned native memory helpers and donor deadline tests pass. The full
kernel build and actual runtime measurements are pending. No default or title
pin is promoted. Wind Waker remains parked.

Raw private evidence is under `diagnostics/services356-critical-path`:
`campaign-results.json`, admission/lean/completion state files, per-field CSVs,
actual PPM/PNG captures, immutable host/CPU receipts, six current exact-binary
GPU fixture results and compiled-check inputs. The final paced completion
repeat overlapped our two-worker CPU preparation/build and cannot qualify an
isolated gain. Twenty-five unchanged copied test cards were hash-verified and
removed (400MiB); originals and evidence remain. Central issue `beads-dvy.1.1`
and campaign `beads-2wy8.1` record progress and explicit failed acceptance.

## Native firmware access and queued VI experiment (N32)

Two independent build choices are implemented: `--firmware-access spans` for
guarded native MEM1 access/stores in the existing BIOS service group, and
`--gx-submission queued` for VI upload/composition/conversion in the Aurora
packet. `checked` and `batched` retain their respective prior implementations;
whole/sliced ownership remains independent. No default is promoted.

All four configurations were built from the same runtime sources. Sixteen real
reset/controller BIOS routes retain zero CPU/DSP interpreter execution and
native misses, with the original memory card unchanged. The two paced audio
checks fail; the other fourteen fixed-work routes pass their execution checks.
Actual GPU contracts pass on each exact graphics binary, including transient
CPU input buffers, geometry changes, mixed scanout, immutable filter/clear
generations, early CPU observations and padding/overwrite preservation. The
queued provider also passes with whole-copy ownership. Native math/GX/font,
bridge/memory-effect checks pass with checked and spans access; 28 workflow,
9 matrix and 3 benchmark-protocol checks pass.

The benchmark now explicitly observes completed GPU scanout before capturing
the final XFB and stopping its timer. Its two endpoint materializations are
included in the reported cost. These samples must not be compared directly to
older endpoint protocols as if only the provider changed.

| Workload/comparison | Guest fields/s A -> B | Process CPU ms/field A -> B | Mean busy A/B |
|---|---:|---:|---:|
| Card, combined AB | 36.806 -> 39.827 | 26.280 -> 25.130 | 65.0% / 61.0% |
| Card, combined BA | 37.043 -> 41.105 | 25.716 -> 24.023 | 67.4% / 52.1% |
| Card, combined isolation | 38.986 -> 38.852 | 24.392 -> 25.434 | 54.2% / 62.7% |
| Card, VI only | 38.986 -> 40.708 | 24.392 -> 24.306 | 54.2% / 56.8% |
| Card, spans only | 38.986 -> 40.314 | 24.392 -> 24.045 | 54.2% / 46.9% |
| Options, combined AB | 50.751 -> 50.858 | 18.837 -> 19.900 | 62.0% / 69.9% |
| Options, combined repeat | 48.202 -> 54.278 | 20.226 -> 18.142 | 68.0% / 56.2% |
| Options, VI only | 48.202 -> 53.707 | 20.226 -> 18.273 | 68.0% / 60.9% |
| Options, spans only | 48.202 -> 47.850 | 20.226 -> 19.965 | 68.0% / 71.0% |

The first Card pairs favor the bundle by 8.2–11.0% throughput and 4.4–6.6%
CPU time; a later pair is throughput-neutral with greater CPU cost. Options
changes direction with load. Treat the small/mixed results as inconclusive,
not a proven general win or regression. Native spans have no convincing isolated
win. Queued VI removes a demonstrated cost: full-route explicit VI worker joins
fall from 3,602 to zero, and mean VI call time falls from 0.89–1.00 ms to
0.066–0.070 ms in the initial fixed samples. Necessary GPU observation waits
remain. This does not establish that the entire removed call time translates
to throughput; Aurora's bounded packet/staging waits remain elsewhere.

Initial Card callback-gap p95 improves from 32.24/31.90 ms to 29.08/27.72 ms;
Options is essentially unchanged at 22.57/22.54 ms. These are hidden host VI
callback gaps, not monitor scanout. Guest cadence comes from guest execution,
not host presents. Exact work counts and unmasked framebuffer differences are
retained in the raw comparisons; the Card draw difference is below 0.2%, while
Options draw/PCM counts match. The current Card framebuffer was inspected.

Paced Card remains 39.23 -> 39.53 fields/s and 20,951 -> 21,123 PCM frames/s,
against roughly 59.94 fields/s and 32,000 PCM frames/s required. Underrun requests
are 513/510 and dropped PCM frames zero. **Full-speed BIOS and clean audio are
not achieved.** Keep the choices experimental; do not pad audio queues or infer
game qualification. Further work should target the remaining measured native
firmware/draw preparation cost and packet/staging backpressure, rather than
claiming another RAM/map-count reduction solves underproduction.

Evidence root: `G:/Temp/Codex/gcnllr/diagnostics/services355-native-present`.
`campaign-results.json` includes all samples, isolated package labels, raw
commands/results, frame statistics, provider/source/binary identities and GPU
contracts; `samples.csv` is the compact export. The four frozen host receipts
are listed in `builds-v2.json` and `builds-isolation.json`. Source cards and
settings are preserved; copied cards and unmeasured initial hosts are cleaned
separately with an audited manifest. All runtime processes/reservations stop
before handoff. Wind Waker remains parked.

## Combined in-packet display submission bundle

The next implementation combines three related changes: encode each immutable
display generation in its existing Aurora command packet, return the allocated
resource handle without a render-worker publication join, and submit/wait for
blocking ordered completion in one handoff instead of poll-then-wait. A real
CPU observation, PE notification or VI scanout still submits the earlier copy
work before consuming it. Copy snapshots precede their clears and later reuse;
encoding failures prevent successful ordered retirement. No guest clock,
interpolation, dropped draws or altered audio workload is used.

The normal framework/title workflow exposes `--gx-submission batched` with
`--gx-copies composed`. `--gx-submission segmented` retains the original
submission implementation and all unrelated native/SDK optimizations. This
choice is independent of `--copy-owner whole|sliced`; whole ownership works with
the batched GPU provider too. Selection is at build time. The default remains
segmented while overall performance qualification is open.

The frozen pre-bundle sliced build and combined candidate ran the same real
reset/controller route, native CPU module, card fixture, rendering and audio
emulation. Each fixed-work interval contains 720 rendered guest fields:

| Menu/pair | Guest fields/s A -> B | Process CPU ms/field A -> B | Mean host busy A/B |
|---|---|---|---|
| Card, A then B | 28.585 -> 32.495 | 33.681 -> 30.317 | 98.4% / 86.1% |
| Card, B then A | 31.433 -> 33.562 | 29.905 -> 29.123 | 79.5% / 83.2% |
| Options, A then B | 39.621 -> 45.489 | 23.286 -> 21.050 | 85.0% / 77.8% |

Observed throughput gains are 13.68%, 6.77% and 14.81%; CPU savings are 9.99%,
2.61% and 9.60%. Results favor the bundle in every pair, including the reversed
Card pair where B had greater mean busy load. Load varies substantially; the
small reversed-pair CPU difference is provisional, and these are not a precise
quiet-host speedup or a game qualification. Options has identical measured
draw/PCM work; Card draw counts differ by less than 0.3%, retained in raw data.
Static checkpoints 600/900/910/1100 match; the known rotating cube at 612 has
small retained differences. No mismatch is masked.

The full fixed-work candidate route records 5,407 in-packet copy encodes,
1,801 observation submissions and **zero ownership-publication joins**.
Timed resident materializations remain zero. A separate paced Card pair still
fails real-time delivery: 29.51 -> 34.92 fields/s, 15,791 -> 18,615 PCM frames/s,
515 underrun requests on each, and zero dropped frames. Missing audio bytes
fall from 771,996 to 636,284. Normal speed remains about 59.94 fields/s and
32,000 PCM frames/s. The bundle does not finish the BIOS speed/audio gate.

Both current-source normal builds were reproduced: segmented submission with
whole ownership, and batched submission with sliced ownership. Both boot the
real Card route with zero CPU/DSP interpreter execution and native misses.
Actual GPU contracts also exercise batched submission with whole ownership.
Copy-filter/halo/clear ordering, mixed VI, immutable replacement, late CPU
reads, texture views/overwrite and padding checks pass. The demand-readback
fixture still maps exactly the four observed generations out of eight, with
zero transfers for unread generations. The 35 framework/matrix checks and
ordered-completion failure/readiness checks pass. Ten real-reset routes ran in
this bundle; the two paced failures are recorded as failures. Source cards stay
unchanged, and the current Card framebuffer was inspected.

Evidence: `diagnostics/services354-batched-submission/campaign-results.json`,
the three paired comparisons, `validation.json`, GPU fixture outputs and
`provider-builds.json`; raw sessions are `load354-00` through `load354-07`, plus
`bios354-floor` and `bios354-current`. The normal new-source segmented recipe
shares the one-handoff completion improvement; N31 isolates submission and
publication, whereas the frozen-baseline timings above cover the full bundle.
No attribution to one individual fix is claimed. Native firmware/GX service
work and remaining presentation handoffs are the next substantial targets.
Wind Waker remains parked; no game or full-speed acceptance is claimed.

## Remaining Card slowdown: measured attribution

The owner requested diagnosis of the still-slow memory-card screen. Reused the
frozen current sliced-owner build; no runtime source, provider, guest clock or
workload changed. A fresh rendered/audio-emulated 720-field interval measured
**36.027 guest fields/s**, **25.022 ms process CPU/field**, and 518.03 draw
submissions/field. It published 2,160 GPU copies, presented 720 fields and
materialized **zero** resident copies during the interval. CPU/DSP interpreter
execution and native misses remain zero. Mean machine busy load was 70.47%,
so this is not a quiet-host result or a before/after improvement claim.
Original native-card bytes were unchanged.

A separate 15-second intrusive stack profile, with local matching host/GPU PDBs
and the verified CPU linker map, resolves the previously unidentified Windows
time. Of 962 diagnostic samples:

- 115 (11.95%) sleep inside Aurora `begin_frame`, called by `segment_frame`
  from display-copy recording/retention. Source inspection identifies bounded
  frame-slot and mapped-staging-buffer acquisition; frame-start pacing is
  disabled. This is buffer/worker backpressure, not a configured FPS cap.
- 80 (8.32%) wait on the render worker's condition variable. Stacks lead to
  completion polling (38), retained-image publication (18), and composed VI
  presentation (16); other short stacks account for the remainder.
- 337 (35.03%) have their instruction pointer in the native CPU module, and
  164 (17.05%) in the native graphics service. Host-side firmware HLE, RAM
  validation/writes, scheduling, C runtime and driver work also remain. These
  are leaf module samples, not exclusive subsystem CPU accounting. Inclusive
  FIFO/firmware caller counts overlap and must not be added together.

The sampled main thread used 11.3125 CPU seconds in 14.9847 wall seconds.
Suspension, stack walks and optional GX timers perturb execution; sample shares
identify paths, not exact percentages of uninstrumented frame time. They must
not be used as a new throughput or audio qualification run.

The composed bridge currently closes/reopens Aurora packets in
`record_display_copy`, and again in `retain_display_copies`, then synchronizes
with the worker to return newly created resources. Aurora has two frame packet
slots and five staging buffers. The measured route publishes three display
copies per guest field: these internal segments consume/recycle slots more often
than VI fields. RAM-download removal therefore did not remove submission,
resource-publication and completion handshakes. No claim is made that merely
increasing pool sizes, shortening sleeps or deleting required waits fixes it.

Audio production is 533.878 PCM frames per guest field, consistent with 32 kHz
at approximately 60 fields/s. At the observed slow simulation cadence that is
only 19,234 PCM frames per host second. This explains underproduction without
an independent DSP interpreter bottleneck; a larger output queue cannot make
missing guest work appear. This fixed-work run does not qualify paced delivery.

Next coherent target: reduce display segmentation and synchronous resource
publication in the graphics ownership/submission provider, preserving immutable
generations, real CPU observations, interrupts and required ordering. Keep the
buildable whole-copy/LLE replacements and existing unrelated optimizations.
Native firmware GX/service work and repeated FIFO-to-packet/draw-plan conversion
are the other substantial target; eliminating only the sampled waits would not
establish full speed. Do not resume map-count tuning now that timed downloads
are zero. Wind Waker remains parked.

Private evidence: `diagnostics/services353-bios-costs/analysis.json`,
`sessions/load353-card-current` (uninstrumented fixed work), and
`sessions/native353-card-stacks02` (separate intrusive profile). Scripts, raw
stacks, provider/binary identities, load samples, actual framebuffer captures
and native counters are retained. The first private profile invocation failed
to import its helper before launching a host; it is recorded separately and
is not a runtime failure. No code/default/title pin was promoted.

## Sliced GPU ownership

The subsequent attribution found that 2,156 of 2,163 downloads on the real
reset/Card route came from partial-copy publication, with five reads and two
shutdown flushes. A newer band overlapped only part of an older immutable
image, and whole-copy ownership downloaded the older image to preserve its
untouched pixels. These were bookkeeping demands, not steady CPU consumers.

The composed group now keeps bounded surviving intervals of dense display
copies on the GPU. Original image geometry and source offsets stay intact.
Actual memory observation writes only the still-owned intervals; newer GPU
results and CPU bytes inside holes cannot be resurrected by an old image.
VI proves complete row ownership before using a native image/view. Partial
rows fall back to exact RAM. Complex layouts, texture copies and a fragment
budget overflow retain whole-copy materialization. Storage is fixed at sixteen
intervals per record; there is no growing overlap history or title-specific
address rule.

Select at build time through `recompcore_build.py` or `native_title.py`:

- `--gx-copies composed --copy-owner sliced`: bounded GPU display intervals.
- `--gx-copies composed --copy-owner whole`: functioning whole-copy reference,
  retaining the same native VI/completion/CPU/SDK/service optimizations.
- `--copy-owner auto`: sliced for composed; whole for the other copy groups.

Both normal builds record the effective provider in their receipts. The two
final frozen hosts have identical source/firmware/CPU identities and differ
only in `copy_owner`. Existing software/eager graphics choices remain available.

The attribution route drops from 2,163 maps to 13: zero partial-publication
downloads, ten checkpoint reads and three shutdown flushes. Full 360-field
routes drop from 2,883 maps to 15. All candidate timed steady-state intervals
have **zero materializations**, versus 719 per 360 control fields or 1,439 per
720 fields. Remaining transfers occur outside steady measurement, for real
observations and shutdown. This is verified work removal, not a claim of the
same percentage change in total execution time.

| Comparison | Paired guest throughput changes | Paired process CPU savings |
|---|---|---|
| Card, earlier package pairs | +38.24%, +11.02% | +22.66%, +9.37% |
| Options, earlier package pairs | +17.44%, +15.98% | +2.66%, +3.05% |
| Card, final identical-source provider pair | +3.21% | +0.43% |

These samples ran without a CPU-load cutoff. Average busy load spans 41.5–97.7%
in the earlier pairs; the final whole/sliced pair records 82.7/87.5%. Do not
turn the large earlier differences into a qualified speedup percentage. The
small final result remains provisional/neutral amid variation. Retain each
package and raw pair separately. All samples render advancing guest fields
with audio emulation enabled; no guest clock, interpolation or workload cut
was introduced. Small native boundary/draw/PCM differences remain in raw data.
Both paced Card checks still underrun: 30.70/33.65 VI Hz and 429 underrun
requests each, with no dropped PCM frames. Normal cadence/audio remains open.

Validation includes identical final RAM (`5EEFBECF`) for both ownership
providers over the same 4,000-operation byte-oracle trace, partial supersession,
newer CPU bytes surviving old-image reads, terminal failure retention, bounded
fragment fallback, real GPU mixed-generation scanout, and actual machine
whole-image/partial-row VI guards. Existing whole-copy/CP/PE checks pass in both
build compositions; 24 title-workflow and nine matrix checks pass. Real reset,
controls, native counters, original cards and static menu captures pass.
Rotating-cube checkpoint differences are retained without masks.

Private evidence: `diagnostics/services350-resident-demand` (attribution),
`services351-owned-slices` (hardware/contracts and four pairs), and
`services352-owner-providers` (same-source provider builds/pair). Each is under
`G:/Temp/Codex/gcnllr`; raw sessions/captures/frame CSVs are retained separately.
`sessions/native352-profile02/profile.json` is a separate suspension profile,
not a performance sample: 388 samples identify static firmware execution,
native draw-plan construction and packet handling as remaining work, alongside
unattributed OS waits. Nearest chunk symbols are not instruction-level
attribution. Future effort should target that larger native service/execution
pipeline rather than further unchanged readback/poll tuning. Wind Waker is
untested and parked; no game, default or title pin is promoted.

## Earlier demand-readback and completion work

The subsequent demand-readback implementation was measured separately in
14 real-reset runs under private `diagnostics/services348-demand-readback`. It
replaces the
prequeued composed path's readback completion signal with GPU submitted-work
events; immutable images download only when actually observed. The hardware
contract exercises five generations and exactly two observations: transfers
and maps fall from five to two, with native scanout/order and exact bytes
preserved. Full BIOS routes reduce maps from 4,327 to 2,883. Card throughput
medians are 38.320 versus 38.327 VI fields/sec: effectively unchanged. Options
pairs are mixed: 49.02 versus 49.02, then 48.10 versus 41.29; the latter candidate
records 59.8% average system load versus 48.4% for its control. Do not label that
mixed result a proven win or dismiss the slower sample. Both paced Card checks
still underrun (32.10/36.05 VI Hz, 429 requests each). All 14 routes retain clean
CPU/DSP native counters and unchanged source cards. Static menu checkpoints
match; Card's rotating-cube differences are retained. The eager streamed
replacement rebuilds and passes its actual GPU/owner/order contract.

The follow-up changes composed retirement to batch physical waits until a PE
token/finish needs ordered delivery, an explicit drain, memory demand, shutdown
or bounded-copy backpressure. Small FIFO/device service quanta no longer force
a wait merely because an owned copy exists. CPU observers retain exact demand
readback and native VI retains GPU queue order. Eight matched real-reset routes
are retained separately in `diagnostics/services349-copy-batching`, comparing
the whole new package against the original prequeued composed host:

| Workload | Paired process CPU savings | Paired VI throughput changes |
|---|---|---|
| Memory Card | +3.44%, +3.06% | +4.31%, +0.49% |
| Options | +9.73%, +0.22% | +8.95%, -3.43% |

These are small provisional observations under changing load, not a qualified
large speedup. All fields and draw counts match within each pair; native chunk
boundary cycle differences and Card's eight-PCM-frame differences remain in
the raw records. Guest clocks/audio/workloads are unchanged. Full-route maps
remain 2,883; explicit retirement barriers fall from roughly 4,348 to 1,441.
Completion events remain around 4,300 because the remaining two materialization
demands per field also progress those events. Fewer barrier calls therefore
do not imply a matching reduction in physical GPU waits. Attribution of those
remaining demands, native CPU work and draw preparation is the next decision;
do not keep repeating unchanged map/poll experiments.

Actual GPU/owner/native-VI/filter/texture/failure checks pass. All eight native
and source-card checks pass, with actual static menu capture comparisons.
Software/eager opt-out behavior has not been removed. The pooled eager
streamed replacement is separately rebuilt and checked. No new paced success
or Wind Waker result follows from this package.

These establish removed GPU work, not a whole-runtime speedup.
The results below describe the earlier prequeued implementation.

Owner requested immediate measurement without the automatic CPU-load cutoff.
The N15 batch completed28 real-reset BIOS runs:24 fixed-work routes (including
warmups and A/A controls) and4 separate paced audio checks. There is no queued
retry from this batch. Wind Waker remains parked.

The composed provider has **no demonstrated speed benefit** in this batch.
Six of eight paired CPU measurements favor the streamed control. Host load and
A/A variation are substantial, so these are observed measurements, not a
qualified causal slowdown percentage. Do not promote the candidate.

## Matched setup and results

Both frozen ABI10 hosts use identical runtime sources, firmware, apploader,
donor pins and the same BIOS-only fixed native CPU/MEM1 module. The only
effective configuration change is `gpu_copies=streamed` versus `composed`.
Aurora, native DSP HLE, native BIOS SDK callers, independent device domains,
owner-thread FIFO translation and publication caching stay enabled on both.
The host is the Ryzen7 9800X3D/RTX3080Ti Windows machine; normal priority and
full inherited CPU affinity preserve renderer parallelism. Each run starts
real reset, clones the same card, uses the same guest-field controls, renders
actual output and emulates audio through a muted/dummy host sink.

Following field1100, each throughput sample measures360 guest VI fields.
Warmups/A/A controls are excluded from these medians; all raw values remain.
Four alternating A/B pairs were completed for each menu.

| Workload | Streamed VI fields/sec | Composed VI fields/sec | Streamed CPU ms/field | Composed CPU ms/field |
|---|---:|---:|---:|---:|
| Memory Card | 40.64 | 36.80 | 21.55 | 23.68 |
| Options | 51.54 | 44.83 | 16.91 | 19.10 |

These are BIOS fields, not game updates or interpolated host presents. Normal
guest cadence is approximately59.94 fields/sec. No full-speed or headroom gate
is passed. Keep the individual samples and A/A variation when interpreting
the table; do not turn these medians into a universal percentage claim.

All28 controller routes retain zero CPU/DSP interpreter execution, zero native
misses and unchanged source cards. Actual captures match exactly at fields600,
900,910 and1100 in every AA/AB pair. Field612 differences remain bounded to the
rotating cube animation and are retained without pixel masks. The candidate's
actual Memory Card capture was inspected and shows the expected card browser.

## Audio and the work still being done

Every paced10-second check fails cadence/audio delivery. Startup/refill is
separate. The required output is32,000 PCM frames/sec:

| Workload/provider | VI fields/sec | PCM frames/sec | Underrun requests | Dropped steady-state PCM frames |
|---|---:|---:|---:|---:|
| Card / streamed | 38.14 | 20,373 | 429 | 0 |
| Card / composed | 33.90 | 18,094 | 427 | 0 |
| Options / streamed | 41.83 | 22,285 | 415 | 0 |
| Options / composed | 35.65 | 19,079 | 429 | 0 |

This confirms guest/audio underproduction on the observed host workload. A
larger queue cannot supply the missing emulated work. These are shared baseline
failures; they are not being presented as newly introduced solely by N15.

The composed path really does execute360 native scanouts per measured route.
RAM materializations fall from1080 to719, approximately one third. However,
the full matched routes still report4327 readbacks queued and4327 mapped in
**both** providers, with similar wait counts and four staging allocations.
This version defers RAM publication but still starts every readback and uses
its ticket for ordered completion. It has not eliminated the corresponding
GPU transfer/mapping work. Reduced materialization counters alone are not a
runtime improvement, nor do these counts establish the whole bottleneck's cost.

The next GPU ownership boundary to evaluate is completion without a CPU map:
retain GPU results, retire completion/order through a GPU completion primitive,
and initiate exact readback only when an actual CPU/DMA/debug consumer needs
the bytes. The eager LLE replacement remains buildable. This is proposed work,
not an implemented or measured win. Reassess larger N01/N08/N18 execution,
memory-span and draw-preparation replacements rather than tuning this candidate
without new attribution.

## Reproduction and evidence

Private evidence root:
`G:/Temp/Codex/gcnllr/diagnostics/services347-load-testing`.

- `campaign-results-immediate.json`: all28 samples, per-workload summaries,
  individual pair results, host/GPU/source/binary identities, counters and load.
- `samples-immediate.csv`: raw sample export; `collect_immediate.py` reproduces
  the analysis from actual session artifacts.
- `bios-*-pair-*-r03.json`: ten offline AA/AB capture and fixed-work comparisons.
- `run-state-r03.json`, `n15-plan/plan.json`, `bindings.json` and
  `source-comparison.json`: executed commands and matched configuration.
- `card-current.png`: lossless inspection copy of an actual candidate capture.
- `sessions/load347-r03-*` under the work root: raw results, host logs,
  framebuffer captures, frame-time CSV and copied-card identity evidence.

Frame-time statistics use actual present-counter bounds and exclude the
checkpoint pause gap. CSV `main_cpu_cycles` is host `QueryThreadCycleTime`,
not guest cycles; guest cadence comes from the execution snapshots. Hidden
VI callback intervals do not establish physical monitor scanout or audible
quality. The older host terminal `passed=false` is a BS1-handoff-only predicate
requiring `!boot`, not this full-menu route's result; the full route uses its
explicit native, DMA, controller and capture checks.

The earlier threshold-deferred attempt remains separate. No default, framework
pin or game result is promoted. Central tracking: `beads-dvy.1.1`, related to
optimization campaign `beads-2wy8.1`.
