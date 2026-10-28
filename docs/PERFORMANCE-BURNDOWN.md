# Correctness and performance burndown

Owner resumed implementation and runtime tests under the focused burndown goal.
The current, boundary-aware candidate list is
[the subsystem optimization burndown](SUBSYSTEM-OPTIMIZATION-BURNDOWN.md).
It places the BIOS native pipeline first and explicitly permits one native
provider to own multiple former systems and their consumers. The entries
below retain historical evidence and older queue decisions; they are not the
current work order or authorization to resume testing.

N31 now supplies the combined display submission implementation and a normal
segmented/batched build choice. Real paired Card/Options samples favor it by
6.77%-14.81% throughput and 2.61%-9.99% CPU time amid changing heavy load; exact
claims remain provisional. Publication joins are zero, encoding stays in the
existing packet, and blocking completion uses one handoff. Whole-copy and
sliced ownership both work, with current-source real BIOS routes and actual
GPU byte/order/filter/texture checks. Paced Card still runs about 35 fields/s
and underruns. Preserve the useful bundle; prioritize larger native firmware
GX/service/draw preparation and remaining presentation handoffs next. Do not
infer completion from packet counts. [Results](BIOS-LOAD-RESULTS.md).

Current Card attribution: 36.03 guest fields/s, 25.02 ms process CPU/field,
zero timed materializations. Separate stacks resolve roughly 12% of diagnostic
samples to Aurora packet/staging recycling sleeps and 8% to render-worker
handshakes. Native firmware/service and graphics preparation remain prominent.
Next coherent target is graphics segmentation and synchronous resource
publication, followed by coarser native GX/service submission. Preserve memory,
ordering and interrupt contracts; do not just shorten sleeps or enlarge queues.
See [current measurements](BIOS-LOAD-RESULTS.md). These loaded diagnostic runs
do not qualify a new speedup, full speed or paced audio. No runtime code changed.

Sliced display ownership now removes the steady bookkeeping downloads:
2,156 partial-publication downloads become zero; timed candidate intervals
materialize no RAM. The whole-copy reference is separately buildable while
retaining the rest of composed GPU services. Read the [full ownership results](BIOS-LOAD-RESULTS.md)
for positive but load-sensitive earlier pairs and the small final same-source
pair. Cadence/audio still fails. Fresh native sampling points at firmware/GX
execution, draw-plan construction and packet handling, plus unidentified OS
waits; prefer a larger native service pipeline over more map/poll tuning.

The subsequent demand-readback/batched-completion package actually removes
one third of GPU maps and two thirds of explicit retirement barriers. Twenty-two
additional BIOS routes retain native execution and source cards. Runtime
results are small/mixed under changing load, with no large speedup or full-speed
audio claim. See [current measurements](BIOS-LOAD-RESULTS.md). Remaining physical
waits/materialization demand and native CPU/draw preparation need attribution;
do not infer runtime gains from barrier counts.

Latest actual N15 comparison: [BIOS load results](BIOS-LOAD-RESULTS.md),28 routes,
8 throughput pairs and4 paced audio checks. No demonstrated gain;6of8 paired
CPU samples favor streamed amid variation. Composed reduces RAM stores but
still queues/maps every GPU copy. Reassess actual lazy readback/completion and
the broader native execution/service boundary before more local tuning.

Current finite inventory and prepared tests:
[native optimization A/B matrix](OPTIMIZATION-MATRIX.md), backed by
`profiles/optimization-cases.json`. Runtime/load testing is deferred by the
owner; the queued controller was cancelled before any attempts. The historical
evidence below is retained, not relabelled as qualification of new candidates.

2026-10-27 native-service exploration is linked to optimization campaign
`beads-2wy8.1` through owning issue `beads-dvy.1.1`. Current package
`gcn-bios-native-composed-async-v1` builds and reaches real BIOS/Card with native
execution and matching root/Card images. It combines CP observation without
raster fences, retained streamed GPU generations, and mixed native VI scanout.
Software/original-routine opt-out338 functions. Performance remains unqualified:
the earlier synchronous composition pair339/340 is load-confounded, and the
revised group is resource-held. Retain each package's raw samples separately.
Wind Waker and other games have not received these packages and have no
campaign result yet. No package default or framework pin is promoted.

This is the implementation queue for [the full goal](GOAL-WIND-WAKER.md), not
a smaller definition of completion. Wind Waker validates a generalized
GameCube runtime. Work solo, keep title-specific acceleration optional and in
title packages, and preserve native saves. Substantial donor subsystem forks
and replacement of current internals are authorized.

## Measurement and promotion rules

- A functioning HLE provider and its corresponding one or more functioning
  LLE implementations must satisfy the same observable caller contract.
  Choose providers at build time; LLE can be slower and internally different.
- Track **correctness**, **built performance**, and **integration** separately.
  Compilation, cache-hit counts, native coverage and a mixed-build boot do not
  establish a speed improvement. One favorable timing interval is provisional.
- Keep one measured reference and change one cooperating provider group per
  comparison. Prefer complete donor pipelines over isolated copied routines.
  Retain a change when it fixes correctness or provides a reproducible benefit;
  remove or defer speculative performance changes that do neither.
- Use the same save payload, route, scene/camera, resolution, render scale,
  interpolation setting and audio emulation where practical. Record remaining
  mismatches, source/binary/provider identities and machine load. Run serially;
  do not benchmark our game against our own simultaneous heavy build.
- For promotion, run repeated alternating baseline/candidate measurements
  under reasonably comparable load. Record other active workloads; do not stop
  other applications to manufacture a result. Loading/shader warm-up is separate
  from steady state. Reuse warmed caches consistently or compare cold starts
  separately. Do not mix the two in a claimed speedup.
- Measure actual guest game updates, guest cycles/update, VI cadence, PCM
  frames/update, frame-time distribution, process/thread CPU costs, GPU work,
  waits and audio starvation. Host presents and interpolation are not guest
  simulation speed. Keep the guest clocks/workload fixed.
- Normal Wind Waker gameplay is approximately 30 updates/sec. The required
  unpaced headroom is at least 39 updates/sec: a critical-path budget of about
  **25.64 ms/update**. Summed CPU time across overlapping threads is a different
  quantity. Continue removing measured dominant costs after reaching 30;
  merely arriving at the normal-speed boundary supplies inadequate margin.

## Current evidence

Normal BIOS follow-up323--326: the main checkout builds a BIOS-only native
CPU module and eager/streamed machine hosts, without a donor title payload.
The guarded physical24-MiB interface enables the optimized CPU to participate
in observed GPU ownership. Main-checkout firmware contracts and21 workflow
checks pass. Actual normal-build boot/cadence/audio is resource-held. Private
complete318/319 reached47.7 VI Hz with225 underrun requests in6.016s; profile320
shows native execution, graphics submission and waits, not a single dominant
poll. Prepared hot blocks321/322 passed the route but established no gain at
44.1 VI Hz. Older pointer-based experiment305 was retired unmeasured. No default,
title pin, normal-speed or Wind Waker gain is claimed. Current pipeline details
and retained evidence: [BIOS native pipeline](BIOS-NATIVE-PIPELINE.md).

BIOS follow-up312--318: the fully hooked native SDK caller group312/315 records
38.65/37.90 VI Hz, with original control314 at30.42; these short intervals are
provisional, and all still underrun. Partial fixed-storage firmware adoption317
records44.05 VI Hz,0.736x guest-clock throughput and240 underrun requests in
6 seconds. It retains actual reset/BS1 bytes, same CPU/MEM1, unchanged guest
clocks, physical24-MiB bounds and clean native counters. Complete candidate318
adds all firmware chunks and a native owner-boundary loop; build/measurement
is pending. It excludes the live retail apploader arena from firmware dispatch.
No candidate is yet normal-speed/audio qualified or promoted. BIOS evidence
does not establish any new Wind Waker gain.

Owner BIOS check294 fails slow/crackly audio, especially Memory Card. A short
read-only interval295 confirms21.10 VI Hz and822 underrun requests over10.09s.
Profile296 identifies fine-grained FIFO handoff waits. Owner translation297
builds and passes the actual copy/PE contracts; paced threaded299/owner298
intervals record19.56/26.36 VI Hz and both underrun. These short loaded checks
are failures, not a qualified comparative gain. Profile302 of the owner path
finds14.2% wait samples versus46.9% in296; firmware-native chunks dominate.
The coupled/eager control303/304 also fails at28.26 VI Hz. Native block
candidate305 is still compiling. Follow-up307 identifies previously implemented
BIOS font/GX/math caller providers absent from the current firmware path;
their current-ABI adaptation passes the maintained ROM-free contracts and is
building as an isolated cooperating group. Actual BIOS behavior and gains are
pending. This work does not establish a Wind Waker gain.

Implementation285--293 (2026-10-26) adds independent device cursors and streamed,
ordered GPU-copy retirement. Normal host builds, actual GPU byte/PE contracts,
software floor contracts and real BIOS routes pass. Captures exposed the first
asynchronous candidate's late guest progress; candidate292 joins submitted GPU
work at the earned service boundary and restores the observed menu/Options
route. A conservative full barrier was narrowed to avoid flushing unrelated
draw assembly; both versions pass the same bounded route. Checkpoint-paused
wall times are not throughput evidence. No speedup, pristine audio or endurance
claim follows. It remains opt-in and requires guarded CPU memory; the guard
cost, whole donor-host adoption and title integration remain open. Builds are
authorized under load; runtime qualification requires comparable conditions.
See [implementation and next checks](COOPERATING-SERVICES.md).

Comparison280--283 was stopped at the owner's check-in: observed280=28.095,
checked281=31.395, checked282=30.345 actual updates/sec; observed283 never ran.
Load differed (55.8/36.4/38.2% busy); the incomplete sequence proves no REL gain.
The earlier271--274 sequence below is historical/incomplete, not still running.

The newer normal source builds240/250 and private execution experiments are
distinct from the historical results below. Build240 and route241 exercise
qualified GPU views and a lagged device cursor. Comparisons243--246 average
30.456 updates/sec for eager CPU/copies versus29.233 for guarded CPU/resident
copies. Readbacks fall, but the complete resident composition is slower.
Cooperative PE/VI250/251 removes measured PE waits and reaches31.116; this
does not establish substantial throughput improvement. Donor247 reaches54.965
with the same original save and nearly identical pose; cloud/clock state is a
remaining workload mismatch.

Private CPU253/host254 caches verified REL permission using observed metadata
write epochs. Actual route255 reaches gameplay, then36.875 updates/sec over
25.464 seconds:939 actual updates,16.216M guest cycles/update,1067.834 PCM
frames/update, zero timed underruns/missing bytes and zero CPU/DSP interpreter
execution/native misses. Native saves are preserved. This single interval is
provisional. The32.448ms process CPU/update includes overlapping host threads.
GCC/Clang contracts exercise arbitrary metadata writes, unlink/rebind, shared
pages, code invalidation and pre-kernel-write notification. Normal
`--native-rel checked|observed` host builds267/268 now pass, as do real
BIOS/apploader/DOL/live-REL/card-load/movement routes269/270. Both retain zero
CPU/DSP interpreter execution and native misses, preserve the source card,
and have inspected actual framebuffers. They reuse CPU253 and retained
firmware generation; no cold-title or final-pin claim. Evidence:
`diagnostics/integration265-rel-view/normal-exit.json` and the corresponding
host/session receipts under the private work root.

The new alternating comparison271--274 uses these normal hosts and the same
CPU253, source card, rendered scene and audio emulation. First observed
interval271 reaches35.261 actual updates/sec over30.60 seconds, with no timed
underruns/missing bytes and31.7% measured system busy. The remaining intervals
are held after the machine became busy. No checked/observed ratio is available
yet; do not present this as a measured comparative gain.

Normal CMake source integration now also passes17 Windows Clang machine
contracts (diagnostics/contracts276-normal), including both REL epoch paths
and the portable observer replacement. A fresh ROM-free MinGW reference build
passes60 CTest entries, including103 Python source/workflow checks
(diagnostics/contracts277-reference); its optional Melee save-import fixture
is absent. No real-media boot or performance claim follows from those tests.

The next combined group256--258 adds verified main-code boundary answers,
immutable native target caching and invalidated scheduler-deadline reuse.
GCC/Clang contracts and all four real native routes pass. B-A-A-B results:

| Session | Group | Actual updates/sec | CPU busy | Process CPU ms/update | Timed underruns |
|---|---|---:|---:|---:|---:|
|259|Bundle|28.226|58.1%|44.767|269|
|260|REL253/254 control|31.094|53.0%|39.250|0|
|261|REL253/254 control|29.961|51.1%|43.153|123|
|262|Bundle|26.806|57.1%|45.068|449|

Bundle mean27.516 versus control30.527 (ratio0.9013) establishes no improvement.
Unequal load limits causal attribution; it does not justify promotion. Keep
this group private until a useful matched comparison or subdivision resolves
the regression. In particular, no scheduler speedup has been demonstrated.
Actual receipts/logs are under `G:/Temp/Codex/gcnllr/diagnostics/execution256-bundle`
and `sessions/{bundle259-title,control260-title,control261-title,bundle262-title}`.
The owner requests30-minute resource checks and30-minute holds when busy.

DSP provider substitution has advanced to tested components, with actual HLE
and strict AOT engines on the same AI/ARAM/AID hardware boundary. The port
preserves donor HLE services, uses actual machine time, propagates DMA/PCM
failure and fixes concrete ROM-mail/IRAM-out differences. It has no measured
gameplay benefit. The normal common-HLE machine now builds and passes actual
BIOS/controller checkpoints with zero CPU/DSP interpreter execution or misses.
The first title route exposed a raw-payload/busy-bit adapter defect; its fix
passes historical negative and corrected positive tests on both compilers,
actual ROM cases and real BIOS/title routes165/163. AOT BIOS166 also completes
with177,841,454 native DSP instructions and zero fallback/misses. Strict title167
stops at uncatalogued microcode. Development172 fixes a reproduced Windows
decoded-table ABI mismatch, then exposes a rejected odd-length DMA request.
The corrected complete-word transfer passes GCC/Clang contracts and discovery189.
Strict title192 now completes BIOS/title/save-load/movement with936,515,515
native DSP instructions, six bindings and zero fallback/misses. The same host
passes BIOS controls193. This is a functioning mixed DSP LLE substitution;
full-speed audio/endurance remains open. See DSP-TRANSPORT.md. The first
configure also exposed bare compiler names in CMakeCache; provenance now hashes
CMake's actual resolved compiler metadata and executable instead.
Cold prepare-only generation and fresh DOL adaptation fixtures also pass;
the complete cold title workflow and pins remain open.

The latest built candidate replaces the small CPU pending-span loop and
integrates texture-copy ownership through GPU lookup, CPU observation and
retirement. The native GPU/owner contracts pass, including a reproduced/fixed
RGB565 quantization defect. Neither static instruction counts nor those GPU
contracts establish runtime headroom. The source-frozen CPU/host builds and
matched routes are complete without a reliable retained gain. Software Link
materials are corrected in private software140 and normal ABI8 route196.
The latter completes BIOS/title/save-load/movement with strict native counters
and inspected actual framebuffer. Broader/final software qualification remains
open; it is a functioning slow replacement, not the performance path.

The raw/I8 conversion difference has a concrete negative regression:
`tools/check_native_intensity.py` passes 28 cases on the scalar floor and
fails eight on the current native GPU. The staged fix observes both copy
trigger bits and uses integer luma rounding. This follows Dolphin's
[copy-control handling](https://github.com/dolphin-emu/dolphin/blob/master/Source/Core/VideoCommon/BPStructs.cpp)
and [hardware-tested conversion](https://github.com/dolphin-emu/dolphin/blob/master/Source/Core/VideoCommon/TextureConverterShaderGen.cpp).
Private rebuilt GPU libraries now pass all28 conversion cases and the existing
ownership/filter regressions. A further exact-I8 view passes independent
nonuniform bytes, RGB/TEXA sampling against RAM decode, publication ordering,
CPU overwrite without rebind and incompatible raw-R8 fallback. Its pre-admission
negative is retained. Normal I8 components and title boot/load/movement now pass;
this does not establish full rendering or performance acceptance.

The integrated sampler can now verify the actual host/runtime/CPU receipts and
attribute CPU samples using the matching PE linker map without reading old
prototype CPU offsets. Map timestamp, preferred base and section-relative
addresses are checked. Suspension sampling is diagnostic and cannot qualify
throughput or pacing. Actual route144 samples77.3% in generated CPU code,
11.6% in the host and9.2% in ntdll. Private existing-kernel route157 identifies
154,056 J3D trig-memory failures versus4,121 deadline failures; rotS also
overwhelmingly fails cosine stability checks. Every first-failed-reason total
matches its actual decline total. Inspect rejected addresses and the memory
contract before changing guards; a deadline relaxation is not supported here.
Route163 identifies aligned cached-MEM1 trig reads rejected as pending-owned
at page granularity. A private trig-only read-preparation candidate retains
the other guards and pure polling predicate. Both compilers pass actual
ownership fixtures, including shared-page non-overlap and terminal failure.
Repeated built comparisons174--177 complete: candidate23.683/24.184 versus
control25.279/23.713 updates/sec under21.0--29.7% busy. The mean ratio is0.977;
no reliable benefit, so the private candidate is not promoted. Keep the default
and move to the larger cooperating CPU/memory pipeline rather than relaxing
more guards simply to increase HLE counts.

The larger native CPU/memory comparison179--182 uses the same eager host.
The preserved pre-ownership generation averages25.515 updates/sec versus21.062
for CPU116 (about21.1% difference), with41--46% system busy. Other generation
and dispatch changes remain confounders. A later closer096/116 pair suffers
substantially different machine load and does not isolate causality. Private
CPU185 keeps current generated code, compiles out ownership machinery only for
an explicitly eager CPU build, and rejects resident binding. Both compilers
pass access/alias/MMIO/journal/reservation and codegen contracts. Its completed
build takes2691 seconds and reduces the module from378,987,520 to328,810,496
bytes. Actual mode2/NULL binding and resident-host rejection are verified;
route210 completes native boot/title/save-load/movement with preserved cards.
Repeated guarded/eager/eager/guarded runs200--203, using the same eager178 host
and unchanged generated bodies, average19.707 versus25.196 actual updates/sec
(27.85% gain). Process CPU cost falls56.326 to44.584ms/update. System busy varies
54--68%; this is a material bounded gain, not an uncontended speed estimate.
Steady-state audio still underruns and both30/39updates/sec gates remain open.
The reviewed adapter is now available through immutable normal preparation
policies;29 real-overlay/source/CLI checks pass. A complete normal cold build,
default promotion and title pin remain unqualified.

Repeated unmodified-donor runs212--215 compare its actor-search shortcut ON/OFF
with the same save payload and rendered/audio-enabled route. Means36.122 versus
35.679updates/sec differ by1.24%, under51--69% system busy. Native-search counters
confirm the enabled path runs; it is not adopted as a material solution to the
gap. Profile216 on CPU185/eager178 samples61.0% in the CPU module,22.5% in ntdll
and13.3% in the host. Host PDBs were not retained for this frozen executable, so
those host/library samples lack precise attribution. Sampling is diagnostic,
not pacing or throughput evidence. Inspect REL validation and remaining actual
copy views before choosing the next pipeline change. Raising the CPU cap alone
does not bypass the already-smaller active audio deadline.

New frozen-host comparisons146--149 and152--155 complete actual boot/load/
movement with strict counters and preserved source cards. They establish no
runtime gain under recorded changing external load. Host128 reaches19.3/20.8
versus control22.4/21.1 updates/sec. I8 reaches23.2/19.1 versus control21.7/22.3,
with the same executable/CPU and changed GPU library only. I8 admission leaves
this scene's3 incompatible materializations/update intact. Keep the conversion
correctness fix and diagnose the remaining actual layouts.

Retained work/evidence under `G:/Temp/Codex/gcnllr`: diagnostics/predicate115,
cpu116-build, owned117-build, contracts117, owned123-quantization-negative,
owned125-contract, graphics126, software127-applied and host128-build.
Software mixed routes are sessions/software112-bios, resident113-bios and
software114-title. Preserve these inputs/captures until integrated comparison;
clean disposable shader/test caches and object trees after qualification.

| Route/candidate | Actual updates/sec | Evidence and limitation |
|---|---:|---|
| Earlier integration | 14.232 | Fails speed and audio. |
| Synchronous new stack, run 051 | 24.886 | 18.1% system busy; 791 underrun requests/25.597 s. |
| First FIFO-worker run, 053 | 29.719 | 20.1% busy; 112 underrun requests/25.472 s. About 19% faster in this bounded comparison; not a sustained pass. |
| Conservative worker with profiling, 054 | 24.667 | 40.4% busy and diagnostic timers; repeated texture bindings no longer assume stopped CPU writers. Not a matched repeat of 053. |
| Worker plus GPU-publication cache, 058 | 23.710 | 58.2% busy during compilation; 2,499,924 generation hits and 7,048 hashes. Functional route passes; no cache speed gain established. |
| Current host, previous REL calls, 061 / 064 | 31.710 / 29.346 | 17.4% / 24.0% busy; alternating baseline/candidate comparison after the build completed. |
| Current host, new REL native calls, 062 / 063 | 30.542 / 29.733 | 20.0% / 24.2% busy; functionality passes, but the four runs do not establish a decisive speed gain. |
| Unmodified BlueWake, run 055 | 48.229 | 22.3% busy; comparable beach view and same save payload. Donor comparison, not our deliverable. |
| Verified GPU-copy reuse, run 071 | 26.562 | 28.0% busy; actual GPU coherence checks pass, no speed benefit established. |
| Fresh unmodified BlueWake, run 072 | 61.737 | 25.6% busy; same beach area/nearby position, remaining render-target/workload differences recorded. Donor comparison only. |
| Preserved host, live operands, 076 / 079 | 28.218 / 29.936 | 34.6% / 23.5% system busy; same CPU-call implementation and host as table candidates. |
| Preserved host, native operand tables, 077 / 078 | 27.350 / 32.497 | 38.7% / 26.6% busy; real boot/movement, 70 prepared bindings and strict counters pass. No reliable speed gain established. |
| Pooled readback, 082 / 083; control 081 / 084 | 30.237 / 30.688; 30.717 / 29.101 | 24.9--27.7% busy. Correctness passes; no substantial throughput gain. |
| Dispatch glue, 091 / 094; control 092 / 093 | 29.938 / 24.367; 26.563 / 24.692 | First pair promising; reverse repeat confounded by 64--71% busy. No reliable gain claimed. |
| Resident XFB, 105 / 108; eager 106 / 107 | 28.063 / 29.038; 26.685 / 27.652 | Same guarded CPU/GPU DLLs, 19.0--23.4% busy; approximately 5% bounded benefit. Real boot/movement and strict counters pass. No steady-state XFB CPU materializations, but speed/audio/headroom still fail. |

These private records are under
`G:/Temp/Codex/gcnllr/recompcore-system/native041`, with donor 055 under
`G:/Temp/Codex/gcnllr/sessions/bluewake-bench055`. Inspect actual receipts and
captures. The 053 result precedes a conservative texture-binding correction;
do not treat it as proven retained performance of the latest candidate.

The current integrated route executes real reset/IPL, retail apploader, DOL
and actual guest-loaded RELs in one CPU/MEM1. Bounded routes retain zero CPU/DSP
interpreter execution and native misses. None of this closes the full goal.

Runs 061--064 use the same host/provider selections and copied save payload,
in A-B-B-A order. They retain about 16.2 million guest cycles and 1,067 PCM
frames per game update, 70 live REL bindings and zero native misses, unsupported
operations or CPU/DSP interpreter execution. System load rose during the run
sequence; the first candidate is slower than the first baseline, while the
second is slightly faster than the second baseline at similar aggregate load.
Reduced resolver counts do not establish a runtime win. Full speed is still
borderline and audio underruns remain; 39 updates/sec and endurance are open.
The complete comparison is retained as `native041/comparison061-064.json`.

The newer 105--108 evidence is under `sessions/<run>` with a compact comparison
at `diagnostics/comparison105-108.json`. Both host closures and exact source
snapshots are frozen as `recompcore-system/resident103-host` and
`eager104-host`, using `resident099-cpu`. The normal built renderer passes the
expanded contracts in `diagnostics/contracts103`. New vertical-filter and VI
CPU-write regressions fix concrete observable differences while preserving
immutable GPU copies and duplicate-scanout skips. The scalar provider/presenter
still needs real mixed boot qualification. Texture-copy ownership plus sampling
before RAM observers is the next coherent larger graphics boundary; merely
omitting `read_efb_copy` would materialize at binding/cache checks anyway.

## Ranked systems queue

Each provider decision also uses the pinned [cross-donor comparison](DONOR-COMPARISON.md).
SA2B and gcn-recomp supply distinct execution, scheduling and service designs;
their game-specific hooks are not shared-runtime behavior. Source comparison
does not count as another title's runtime or performance qualification.

### 1. Native CPU calls and live REL execution — built and measured, gap open

- [x] Integrate fixed native CPU/MEM1, actual boot/loading and live code checks.
- [x] Retain guarded donor direct calls for verified main-executable code.
- [x] Implement relocated REL24 native calls and local caller continuations;
      compiled GCC/Clang checks cover live placements, DOL/REL callees, cycle
      budget, IRQ and exception exits.
- [x] Finish the complete 415-REL build and execute its actual gameplay route.
- [x] Compare the preserved previous module and candidate with the same host
      and providers in repeated alternating runs, recording changing load.
      Runs 061--064 do not establish a decisive performance improvement.
- [x] Check native-call return PC and guest stack identity together; a compiled
      negative regression exposes premature return at an inner frame sharing
      the caller's return address. Corrected GCC/Clang contracts pass.
- [ ] Confirm unchanged outcomes, advancing guest work, static execution and
      zero native misses. Attribute any gain before adding another CPU change.
- [ ] Profile remaining dispatch, code lookup/verification, save/restore,
      memory-access and instruction-emission cost. Adopt larger donor execution
      paths where they dominate. Generated size/build time may increase.
- [x] Identify lost fixed-storage optimization at live REL operand reads;
      a live-bias Clang probe demonstrates intermediate CPU stores eliminated
      by separate storage. Implement verified binding-time operand tables;
      compiled GCC/Clang and loader refresh/rejection checks pass.
- [x] Finish that full REL rebuild and measure real gameplay against the
      preserved pre-operands module with the same host/providers. Compiler
      assembly and contract checks do not establish built game throughput.
      Alternating 076--079 passes the functional route but does not establish
      a reproducible speed gain under the recorded changing load.

Contract: real CPU continuation/registers and memory effects, actual linked
code identity and lifetime, architectural exceptions, required device/interrupt
boundaries and guest time. Floor: ordinary verified AOT/native chassis and
original guest bodies; no interpreter on accepted routes.

### 2. Cooperating graphics translation and submission — implemented, qualify

- [x] Adapt donor worker handoff and buffer reuse; translate outside queue lock.
- [x] Keep GPU-to-MEM1 publication and PE finish/token effects ordered on the
      machine thread. Drain/peek/present/shutdown service effects while waiting.
- [x] Preserve current ordered EFB reads and terminal error propagation.
- [x] Exercise actual BIOS/menu/card browser and dock-to-beach routes.
- [ ] Re-measure the latest worker against synchronous translation, with the
      conservative texture-binding correction present in both appropriate paths.
- [ ] Measure remaining forced drains, queue/lock waits, recording transitions
      and worker imbalance. Adopt the donor's cooperating scheduling as a unit
      where that removes cost; preserve the required fences and completions.
- [x] Instrument drain reasons and renderer costs. In one steady 5.02-second
      diagnostic interval, VI drains consume 697 ms and PE reads 837 ms;
      worker copy work consumes 1,126 ms. These overlap, not an additive saving.
- [x] Implement/test experimental completed-XFB scanout with donor recording
      ownership and lock release across owner effects. Real GPU checks include
      ordered copies/tokens, current EFB peeks, band clears and VI pixels.
- [x] Measure that candidate in alternating runs 067--070. Candidate
      22.963/23.639 versus baseline 22.543/28.643 updates/sec as system busy
      falls from 51.4% to 26.4%. No decisive gain; full VI barriers stay default.
- [ ] Check scene/camera/area transitions and renderer failures, not only idle
      beach rendering. Keep software GX/CP/XF/BP/PE behavior usable as the LLE
      replacement through the integrated machine; its new-stack port and real
      gameplay substitution remain open.
- [x] Build a synchronous eager software-GX ABI7 provider from the maintained
      scalar rasterizer without a legacy CPU executor. Isolated GCC/Clang
      contracts cover actual geometry, live display-list changes, copy/PE
      order, exact YUY2/padding, Z16 and color/depth/scanout peeks, plus terminal
      errors. Presenter binding, build selection and integrated boot remain open.
- [x] Build the matching SDL scanout-only presenter against the current SDL3
      dependency. Actual hidden render readback passes Direct3D11/software,
      resize/lifecycle/bounds and audio-preservation checks. Machine binding
      and real software-rendered boot/gameplay remain open.

Contract: submitted geometry/state/resources, ordered copies, observable
completion/interrupts, EFB reads and framebuffer publication. Scheduling need
not reproduce LLE internals.

The next candidate should address cooperating graphics scheduling across rows
2 and 4. The default source drains queued GPU work at every VI presentation and
again when obtaining renderer status. This is a concrete serialization point,
not yet a measured attribution of the whole performance gap. Instrument wait
reasons and CPU/worker overlap, then evaluate the donor's recording ownership,
handoff and presentation pipeline together. Avoid making the worker wait for
the machine thread while that thread holds a recording lock. Preserve required
copy publication, EFB observations, PE completion and interrupt ordering; a VI
scanout of a completed XFB need not automatically wait for unrelated later work.
The first candidate comparison above is complete without a proven gain. Do not
promote it on removed-barrier counts alone. The copy path remains a priority:
our materialization/coherence adaptation currently discards most donor GPU
copy images; qualify reuse against produced bytes and actual memory before
attempting deferred/batched materialization and its CPU/DMA observation paths.

### 3. GPU-visible memory and texture/resource caching — optional candidate

- [x] Preserve actual-content hashing as a build choice.
- [x] Adapt donor cache-flush/device-write publication; wire actual DCBST/DCBF
      callbacks and concurrent-safe page generations.
- [x] Separate GPU texture publication from actual-MEM1 EFB-shadow invalidation.
- [x] Exercise the candidate on the real boot/gameplay route; native and
      portable/concurrent boundary checks pass.
- [ ] Compare hashing versus publication caching with the same module/worker
      after the heavy build finishes. Check dynamic textures, TLUT changes,
      copies, DMA and CPU modification/flush ordering, including captures.
- [ ] Promote only after correctness and measured runtime benefit. The Windows
      stopped-writer page-watch experiment has no proven benefit and stays off
      the default path. It is not required for donor publication caching.

Contract: the texture contents visible to GPU consumers after required cache/
DMA publication, and correct invalidation when actual copied MEM1 changes.
Do not retain an old EFB image based solely on a flush-only page stamp.

### 4. GPU copies, readback and VI presentation — measured remaining waits

- [x] Preserve correct copy layouts, stride padding, actual readback and peeks.
- [ ] Attribute steady-state texture-copy, XFB readback, scanout upload and
      GPU/CPU fence time separately. Existing profiles show meaningful waits.
- [ ] Evaluate the donor's GPU resource/copy ownership and presentation pipeline
      together. Remove avoidable round trips where consumers can stay on GPU.
- [ ] If CPU materialization is deferred, implement every necessary CPU/debug/
      DMA observation path and ordering guarantee. A stale RAM framebuffer is
      not a performance solution. Keep ordered materialization as the floor.
- [ ] Validate captures of actual output, CPU-visible copy bytes, EFB peeks,
      texture reuse, partial copies and scene transitions against the floor.
- [x] Retain packed GPU copy images behind expected-output-byte hashing and
      sampled-layout checks. Real GPU regressions cover CPU overwrite and
      RGBA8-to-I8 reinterpretation. Run 071 reaches the real movement route.
- [ ] Establish its runtime benefit and broader qualification; 4,749 cache
      hits alone do not establish improvement. Ordered materialization still
      occurs; batching/deferment requires complete CPU/DMA observation handling.
- [x] Build pooled staging/event-wait readback and check actual GPU copy bytes,
      CPU rewrites, incompatible texture views, PE ordering, EFB reads and VI.
      The contract run uses 39 reads/two allocations/zero fallback polls.
- [x] Measure that readback host against the exact preserved host with the same
      native CPU module; retain runtime DLL identities, not only EXE hashes.
      Alternating 081--084 does not establish a substantial speed gain.
- [x] Evaluate the donor's incremental trace drain with complete FIFO handoffs
      instead of 1 KiB parse boundaries. The candidate and a single-entry
      20,000-token ordering regression build and pass actual GPU checks.
      Profiled run 089 is not an isolated speed comparison.
- [x] Implement immutable encoded GPU XFB generations and explicit
      publication/materialization/retirement ABI. Real GPU fixture 095 covers
      publication before PE, different generations at the same destination,
      direct scanout, exact YUY2 and stride padding, and released tokens.
- [x] Implement portable bounded ownership with conservative concurrent page
      queries. GCC/Clang fixtures cover overlaps, partial writes, complete
      overwrite, eviction, reentrancy and failed materialization/destruction.
- [ ] Integrate generated CPU and all actual bulk-observer barriers, then
      compare resident/eager providers on real boot/gameplay with exact captures.
      Renderer-only fixtures do not qualify deferred gameplay memory.
- [x] Exercise logical publication invalidation and resident-scanout followed
      by CPU overwrite in the host graphics contract. Notify native image
      ownership explicitly rather than assuming a write journal is installed.
- [x] Pass the expanded actual GPU cached-pointer regression. It reproduces
      stale white texels against the first ABI 7 binary when a display copy
      replaces already-bound texture memory. Guards before texture/palette
      epochs and expected-copy hashing pass an isolated threaded provider
      build, including exact white-to-gray output. Full-host gameplay remains
      unqualified until the source-identified rebuild and real route pass.

### 5. Device scheduling, guest clock and idle/event delivery — profile next

- [x] Integrate guest clock, real VI/SI, decrementer, DSP/PCM and GPU progression.
- [ ] Measure dispatch frequency, service polling, forced observation/drain
      boundaries, OS idle and scheduler cost after native-call improvements.
- [ ] Adopt donor event/deadline/idle mechanisms as cooperating services where
      they are cheaper. Batch unobservable work; preserve required ordering,
      interrupts, input response and normal simulation time.
- [ ] Exercise BIOS controls, title/game transitions, loading and a mixed
      low-level scheduling/device configuration. Do not alter guest clocks or
      skip updates to reach the throughput target.

### 6. SDK math, animation and geometry — already borrowed; keep general

- [x] Integrate donor matrix/vector/J3D/skinning providers behind code checks.
- [x] Run a real mixed build with all five SDK/title-math providers disabled:
      original native bodies boot, load the save and move on Outset alongside
      graphics/DSP HLE. Run 059 retains zero fallback/misses/rejections.
- [ ] Retain caller/result/memory comparisons and broader mixed configurations
      on the final candidate, including animation/camera/area transitions.
- [ ] Add further generalized kernels only for demonstrated hot paths. Keep
      title-specific geometry/search/actor shortcuts optional and confined to
      title packages; measure their individual value before making them normal.

### 7. Audio production, DSP and host delivery — correctness plus sustained gate

- [x] Integrate donor native DSP HLE/ARAM/AI and PCM delivery; count generation,
      missing requests, queue starvation, drops and interpreter execution.
- [ ] Separate slow simulation starvation from producer scheduling, queueing,
      resampling and host callback defects once gameplay has execution margin.
- [x] Integrate static DSP/low-level replacement into the new machine. Strict
      route192 runs BIOS/title/save-load/movement with 936,515,515 native DSP
      instructions, six bindings, zero fallback/misses and a complete journal;
      route193 verifies BIOS controls on that host. Graphics/SDK HLE remains
      enabled, exercising this mixed configuration. See DSP-TRANSPORT.md.
- [ ] Recheck DSP substitution and remaining provider groups on the final
      selected pipeline, including sustained gameplay and audible fidelity.
- [ ] Qualify normal audio at paced normal guest speed without steady-state
      underruns. Report loading stalls separately. Never hide slow simulation
      through audio stretching; keep audio emulation on in headroom benchmarks.

### 8. Boot, disc, input and persistence — regression guards and missing proof

- [x] Execute actual reset/IPL/apploader/DOL/live REL; retain BIOS control and
      copied-card browser captures. Read the existing native save into gameplay.
- [x] Maintain tested EXI raw-card programming/DMA/atomic backing behavior.
- [x] Validate an actual new game save and fresh-process reload on a disposable
      card copy, including guest success and changed persisted data. Preserve
      all source/user cards and settings.
      Runs 074--075 save through the real menu, validate directory/BAT/file
      chains, display the updated timestamp in a fresh process and reload/move
      in Outset. Source and saved cards remain intact. This uses the preserved
      CPU candidate with current services during compilation, not a speed pass.
- [ ] Recheck persistence on the final selected performance candidate.
- [ ] Qualify relevant firmware, DI, SI, clock and persistence provider mixes
      through the same machine state. Use them as guards for fast-stack changes.
- [ ] Keep BIOS rendering/control/audio working. The documented prolonged BIOS
      card timing issue remains deferred; do not substitute its investigation
      for the measured Wind Waker performance work.

### 9. Reproducibility and final qualification — required completion gate

- [ ] Bring the selected pipeline into the normal framework/title build and
      run workflow; verify source identities, private generation, provider
      selections and framework pins from that workflow.
- [ ] Commit/push validated implementation, update title framework pins and
      document remaining defects without claiming unmeasured experiments pass.
- [ ] Sustain ten minutes of controllable representative 3D gameplay with
      movement, camera changes and area transitions at normal guest speed.
- [ ] Demonstrate at least 1.30x rendered, unpaced throughput with audio emulation
      on, while independently proving stable normal-speed pacing/audio delivery.
- [ ] Retain framebuffer/execution liveness, source/build/provider identities,
      interpreter/miss counts, frame times, audio counters, save/reload and
      provider-substitution evidence. Close missing or failed checks explicitly.
- [ ] Launch normal BIOS and Wind Waker windows with normal audio for the owner.

## How to work through the queue

The native-call and initial VI comparisons are complete without decisive gains.
The binding-time native-operand comparison is complete without a reliable gain.
The current rebuild adds deferred GPU-memory observation to the native CPU and
host. Immutable generations and cached-texture observation pass an isolated
threaded GPU contract; actual BIOS/gameplay and eager/resident timings remain
open. Measure the built paths before another large experiment. Continue adopting cooperating
graphics/copy ownership from measured costs, then re-rank rows 1--7 from the
resulting profile. The order is a priority queue,
not a requirement to finish every small item before a larger win. Keep rows
8--9 as explicit acceptance guards. The 39 updates/sec requirement is a minimum;
the donor's demonstrated 48.229 and fresh 61.737 runs are useful headroom references,
not a promise that every remaining difference has one cause.

Keep a short ledger for each measured scene: critical-path ms/update, main and
worker CPU time, GPU/readback and synchronization time, audio starvation and
machine load. Do not add overlapping thread times as if they were serial costs.
For each next change, name the measured cost it removes. If a repeated built
comparison does not improve performance or fix correctness, defer or remove
the experiment and move to the next material cost. Validate the combined
selected pipeline again; isolated gains are not necessarily additive.

For each provider record: donor/source identity, caller contract and LLE
replacement, correctness evidence, before/after rendered guest throughput and
frame-time/audio evidence, retained defects, and the final default decision.
Prefer complete cooperating donor systems where they eliminate more cost.
Do not trade away optimizations merely to mirror LLE internals. Do not call a
system complete until both its observable correctness and performance claims
have the matching evidence.
