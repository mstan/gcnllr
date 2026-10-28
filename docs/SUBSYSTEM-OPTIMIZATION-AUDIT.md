# Supporting subsystem optimization audit

Supporting evidence and detailed opportunities retained from the earlier inventory.
This is not the ordered work queue. Use [the focused burndown](SUBSYSTEM-OPTIMIZATION-BURNDOWN.md)
for current priorities and item IDs; labels below belong to the earlier audit.

# GameCube optimization burndown: replace the useful runtime boundary

Owner checkpoint, 2026-10-27. Implementation and runtime testing are stopped.
This is the consolidated candidate inventory requested at that checkpoint,
not authorization to resume the campaign. Wind Waker remains parked.

## Governing architecture

Start with the useful caller-visible operation, not today's module boundary.
One native HLE implementation may replace several LLE systems, their private
memory representations and their consumers. Moving or widening that boundary,
changing APIs and substantially forking a donor runtime are authorized.
Existing callbacks, CPU structs, per-register traffic, intermediate buffers,
guest scratch writes and per-instruction bookkeeping are not preservation
requirements merely because the current implementation uses them.

Keep the behavior callers actually observe: required results, visible memory,
input, rendering, audio, persistence, callbacks, interrupt/order dependencies
and required timing. CPU/DMA/debug readers are observers too. If those readers
make a narrow interface expensive, consider owning them inside the larger
replacement. Do not globally assume RAM is current when an outside reader can
observe a deferred GPU result. Do not invent observers or continual LLE-state
publication just to permit hypothetical live switching.

Each HLE provider must have its corresponding functioning one-or-more LLE
replacements selectable at build time, including representative mixed builds.
They need not share internal machinery, intermediate state or save-state
formats. LLE may be slow. HLE may use native algorithms, batching, caches,
GPU-resident work and permitted practically unnoticeable approximations.
Static/AOT execution and real reset/IPL/BIOS remain product requirements.

N22 (software LLE graphics) and N23 (static-DSP replacement) remain substitution
and correctness gates. Keeping those floors functioning is required; it is not
itself evidence of an optimization or a promise that the floor will be fast.

Authority: [HLE policy](HLE.md), especially sections 3-6; the owner clarifications
in [architecture](ARCHITECTURE.md); and
`F:/Projects/recomp-template/OPTIMIZATION.md`. This inventory supersedes older
queue priorities that assume current runtime boundaries must be preserved.

## Absolute first: finish the native BIOS pipeline

**P00 — Real BIOS/Memory Card native execution, memory and draw preparation as
one cooperating performance package.** This stays at the top of the burndown.

The objective is the [BIOS native-pipeline goal](GOAL-BIOS-NATIVE-PIPELINE.md):
smooth real BIOS, clean audio and at least 1.30x rendered unpaced guest
throughput, followed by correctness, substitution and sustained qualification.
It is not just a CPU coverage or native-code compilation task. Existing N29
is the coherent-package comparison, not an independent additional subsystem.

Current authoritative position:

- Original static CPU execution, native SDK services, fixed CPU/MEM1 and
  substantial Aurora/RecompCore graphics/audio work already exist.
- The replacement draw sink lost existing direct-vertex fusion in 379. That
  was restored in 380/381, but no useful win was established. Keep the original
  retaining renderer/fusion; do not repeat that replacement unchanged.
- In-turn whole GX calls plus staged memory effects were built in 383/385.
  Apparent 386 gains are confounded by much lighter competing load.
- The additional owner-page/FIFO bundle in 388 did not demonstrate a win.
- Combined389 now builds the donor lean-memory/deadline passes together with
  behaviour/return-range execution, using checked native GX caller entries.
  It is built, **not runtime-qualified**.
- Comparison390 stopped because its controller still referenced older 387
  hosts while selecting CPU389. The checker rejected the selection before the
  candidate process launched. This is an experiment-binding defect, not an
  observed CPU389 boot failure or a performance result. No test is still live.
- No candidate has met the full performance/audio/endurance goal or been
  promoted. Whole-boot beam polling was startup calibration: the isolated
  Card interval had zero VBEAM reads. More beam-poll tuning is not the next
  steady-state Card fix.

When implementation is authorized again, finish the correctly bound short
comparison first: control CPU383 with its matching behaviour host, candidate
CPU389 with its matching behaviour-memory host, same GX services/rendering.
If it loses, reassess the wider execution/service ownership boundary below;
do not spend a long correctness campaign qualifying the loser. If it succeeds,
continue the goal's performance-first/correctness/retest cycle. A partial gain
does not complete P00.

Raw evidence: `G:/Temp/Codex/gcnllr/diagnostics/services356-critical-path`,
including `pipeline-389-results.json`, `combined389`, `interleaved386`,
`interleaved388` and the failed preflight `interleaved390`.

## Coherent packages to evaluate after or inside P00

These packages overlap deliberately. They are alternative useful ownership
boundaries, not a requirement to implement everything independently. Select
from measured end-to-end cost, remove an entire category of work, and measure
the built package promptly. The detailed opportunities below identify what a
package may own.

| Order | Package and boundary that may change | Current position |
| --- | --- | --- |
| P01 | Whole native execution/service owner: CPU storage, dispatch, guest time, exceptions, device cursors, native calls and service publication together | A bounded donor-host adoption audit already identifies a feasible real-reset seam. Still not adopted or measured as a complete replacement. Do not preserve `machine.c` as an architectural obligation. |
| P02 | Native execution plus SDK operations and memory: direct continuations, whole calls, operation-local state, bulk input/output publication | Some pieces implemented; complete donor CPU pipeline and substantially wider native operations remain candidates. |
| P03 | Native draw producer-to-consumer service: GX calls, geometry preparation, state/resource lifetime, command construction and Aurora submission | Current CPU/GX helpers still feed a command frontend. A wider provider may avoid encoding and decoding the same operation, while retaining required FIFO effects for outside observers. |
| P04 | GPU ownership plus all relevant consumers: copies, textures, VI, PE and CPU/DMA/debug observations | Substantial deferred/owned mechanisms exist. Further gains require removing remaining real costs or owning consumers; bypassing demanded RAM observations is not a solution. |
| P05 | Guest execution/time/OS wait service: earned guest time, event deadlines, interrupts, context scheduling and idle completion | Cached independent domains exist. Evaluate remaining redundant service work and complete donor scheduling/context approaches together. |
| P06 | Native audio service: identity-qualified DSP protocol, ARAM/AI progression, mixing and PCM delivery | Native DSP HLE and static-DSP floor exist; sustained output remains unqualified. Separate guest underproduction from host delivery defects. |
| P07 | Native loading and module lifetime: DI/media, apploader handoff, code identity, relocations, REL binding and publication | Real integrated route and partial validation caches exist. Larger reusable replacement is parked until title work resumes. |
| P08 | Native peripheral transactions: EXI/SI/RTC/card protocol plus buffering, persistence and completion | Functioning devices exist. Candidate for whole transactions if measured cost warrants it; preserve actual native saves and required device behavior. |
| P09 | Production host and generated-code policy: resource ownership, allocation, transport, diagnostics and compiled layout | Cross-cutting support for the packages above. Do not substitute low-impact local tuning for the largest demonstrated obstacle. |

## Complete current subsystem opportunity inventory

“Candidate” is an opportunity to assess, not a measured win. “Existing” means
some implementation exists, not that current acceptance passed. “Reassess”
means previous results do not support repeating it unchanged. “Parked” requires
title scope to resume. Existing N identifiers link these opportunities to the
37-case [prepared A/B catalog](../profiles/optimization-cases.json); this wider
inventory does not pretend every candidate has a runnable test.

### CPU, native operations and executable lifetime

| Item | Opportunity and useful replacement boundary | Position / catalog |
| --- | --- | --- |
| C01 | Adopt the complete donor CPU/chassis/service path rather than repeatedly adapting pieces through our owner loop | Candidate; P01, N01. Existing bounded whole-host audit must be reused. |
| C02 | Direct native inter-chunk calls, returns, indirect continuations and save/restore families, with only required owner exits | Candidate for BIOS; partial title work exists. BIOS attachment currently disables donor direct calls/edge filtering. Adapt identities and boundaries; do not import donor title watch lists. N06. |
| C03 | Fuse native execution regions and keep registers/temporary state local instead of round-tripping through shared CPU state | Candidate; N05/N33/N36. Wider scope may include callers and consumers. |
| C04 | Compose fixed CPU/MEM1, inline semantics, gather, lean memory, deadline and return passes as one compiled pipeline | Existing pieces; combined389 unmeasured. N02/N05/N33/N35. Separate experiments did not qualify the full combination. |
| C05 | Replace whole SDK/font/GX/math/geometry operations with native algorithms and batched outputs rather than replaying instructions | Partial BIOS and title services exist; widen only identified hot operations. N03/N36. The replacement need not reproduce scratch traffic. |
| C06 | Bind native call/code certificates once per relevant code generation instead of repeated hashing, copying or validation | Candidate/partial existing caches; N04/N06. Invalidation and code lifetime must cover actual mutations. |
| C07 | Resolve REL operands, relocations, indirect tables and callable targets at safe binding/lifetime boundaries | Partial implementation, previous gains mixed; title parked. N06. Keep dynamic guest loading and post-unlink callback evidence in scope. |
| C08 | Improve remaining expensive semantic emission: constant/register propagation, FP/paired-single and integer operation families | Candidate after attribution; N05/N07. Inline FP already exists; native coverage alone is not new performance. |
| C09 | Eliminate unnecessary cache-instruction, exception/context and reservation bookkeeping by owning the operation that needs the result | Candidate at a wider declared contract; N01/N05/N12. Preserve outside consumers, actual exceptions and required reservation effects. |

### Memory, ownership and publication

| Item | Opportunity and useful replacement boundary | Position / catalog |
| --- | --- | --- |
| M01 | Own a native operation's inputs, outputs and their consumers so scalar address resolution/ownership checks are unnecessary inside it | Primary candidate; P02/P04, N08. Broaden the boundary instead of repeatedly optimizing per-access guards. |
| M02 | Publish only required outputs at meaningful observations, avoiding intermediate guest stack/scratch writes and private bookkeeping | Partial staged/whole-call mechanisms exist; broader candidate. N08/N32/N36. Real observable memory must remain correct. |
| M03 | Merge memory preparation, invalidation, dirty generations, journal/reservation handling and commit notifications per actual transaction | Owner publisher and span commits exist; 388 bundle did not win. N08/N28/N32 plus current private experiments. |
| M04 | Remove repeated byte swaps, alias/bounds lookups and copy passes through direct validated spans or native representations | Candidate; N02/N08. Include alias, overlap, cross-page and MMIO edges in the eventual contract check. |
| M05 | Replace repeated resource content hashing with invalidation/publication generations and stable bindings | Partial implementation; N04/N10/N16. No assumption that a generation proves unchanged bytes without complete writer coverage. |
| M06 | Choose an ownership model for a complete cooperating build: eager bytes, guarded deferred resources, or larger native-owned consumers | Existing alternatives; N09/N15/N16. Eager CPU cannot simply read deferred stale RAM. Title comparisons are parked. |
| M07 | Remove copies between guest RAM, staging, decoder buffers and native resource views through immutable lifetime ownership | Candidate/partial implementation; N08/N15/N16/N28. Include memory capacity/backpressure costs. |

### Guest time, scheduling, waits and context

| Item | Opportunity and useful replacement boundary | Position / catalog |
| --- | --- | --- |
| S01 | Replace coupled polling/advance with one earned-time/deadline owner for the cooperating device stack | Independent cached domains already exist; complete donor-owner alternative remains candidate. N01/N11. |
| S02 | Cache pending IRQ/yield/deadline predicates and service only dependencies whose state or deadline changed | Partial implementation; N11/N14/N37. Avoid rescanning/synchronizing unrelated devices at every access. |
| S03 | Replace understood idle/poll loops with native wait/event completion and earned guest-time progression | Candidate; N12/N37. Card VBEAM polling is specifically not a demonstrated remaining target. |
| S04 | Replace SDK context save/restore, guest thread selection and callback dispatch as a coherent OS service | Candidate; N12. Compare BlueWake context handling, SA2B's guest-CPU baton and lunchbox native contexts without importing title assumptions. |
| S05 | Remove tiny producer/worker wakeups and forced chassis returns by keeping cooperating work under one owner or submitting whole jobs | Owner FIFO path already exists; N13/N20/N28. Any further change must remove a remaining measured handoff. |
| S06 | Batch timing/accounting across native operations while preserving required interrupt, input, audio and completion observations | Partial block/service work; N05/N11/N12. Exact per-instruction bookkeeping is not a blanket HLE obligation. |

### Draw preparation, geometry and GPU submission

| Item | Opportunity and useful replacement boundary | Position / catalog |
| --- | --- | --- |
| G01 | Native transform/state/geometry-to-Aurora submission, avoiding guest GX-byte construction followed by immediate re-parsing | Major wider-boundary candidate; P03, N01/N03/N18/N20/N36. Own any consumers of the bypassed representation. |
| G02 | Prepare immutable draw/shader/state plans once and update only the fields that change | Candidate/partial donor mechanisms; N18. Current draw-plan construction remains a sampled cost. |
| G03 | Fuse compatible draws and eliminate duplicate state/uniform/resource preparation across an operation | Existing direct-vertex fusion must be preserved. Replacement sink 379/381 is a reassess result, not a win. N18/N19. |
| G04 | Decode vertex/index formats and topology as native batch jobs, including prepared formats and reusable conversion | Candidate; N19. Preserve actual geometry, ordering and supported format behavior. |
| G05 | Consolidate gather, FIFO RAM effects, CP transitions, frontend parsing and packet assembly | Partial native batching exists; 388 did not win. N13/N20/N36. A larger provider may avoid the intermediate representation entirely. |
| G06 | Combine render packets, resource publication and copy/VI encoding without synchronous handoffs between each stage | Substantial queued/in-packet work exists; N14/N31/N32. Remaining packet boundaries need measured attribution. |
| G07 | Reduce upload/uniform/descriptor allocation and staging copies through native resource arenas and stable lifetime ownership | Candidate; N18/N21/N28. Evaluate the whole allocator/submission lifetime, not just pool sizes. |
| G08 | Remove avoidable command-buffer, staging-recycle and worker submission waits; overlap genuinely independent work | Candidate where still measured; N13/N14/N21/N28. Existing old wait profiles do not prove today's bottleneck. |

### Textures, EFB/copies, completion and VI

| Item | Opportunity and useful replacement boundary | Position / catalog |
| --- | --- | --- |
| V01 | Keep EFB/texture/XFB generations GPU-resident through native consumers, downloading only for an actual outside byte observer | Substantially implemented; N15/N16. Card-only tested intervals already report zero timed materializations: do not sell their removal twice. |
| V02 | Replace partial-copy preservation/reconstruction with surviving ownership intervals and ordered immutable generations | Sliced owner exists; N15/N16/N31. Further work requires remaining cost evidence. |
| V03 | Retire guest PE/copy completion through owned ordered work rather than a physical GPU execution fence at every boundary | Owned/physical build choices exist; N14/N34. Actual bytes still materialize on outside observation. |
| V04 | Native VI/display consumer with retained mixed spans, batched encoding and no duplicate CPU display conversion | Substantial composed/queued implementation exists; N15/N32. Preserve actual scanout coverage, resize and overlays. |
| V05 | Identity-qualified native/GPU texture and TLUT conversion, format views and conversion reuse | Partial formats/views exist; N17. Correct nonuniform content, filter/quantization and invalidation remain required. |
| V06 | Consolidate texture binding/hash/invalidation and resource lifetime with the draw consumer | Partial caching; N10/N16/N17/N18. A broader provider can avoid repeated lookups and preparation. |
| V07 | Prepare/persist shader and pipeline caches; remove compilation and cache-rebuild stalls with correct cold/warm identities | Candidate/fixture gap; N21. Cold/startup benefit is separate from steady guest throughput. |

### DSP, mixing and PCM delivery

| Item | Opportunity and useful replacement boundary | Position / catalog |
| --- | --- | --- |
| A01 | Native identity-qualified DSP protocol/mixer owning mailbox tasks, ARAM accesses and task completion | Native DSP HLE exists; wider protocol/task consolidation remains candidate. N23/N24. AX, Zelda/JAudio and BIOS protocols are not interchangeable merely because all are GameCube audio. |
| A02 | Larger static DSP operations/blocks, native mixing/resampling/SIMD where useful, with a functioning portable/reference path | Static DSP floor exists; candidate for measured residual cost. N23/N24. Native HLE is not microcode AOT. |
| A03 | Coalesce DSP/AI/DMA service and PCM production around buffer deadlines instead of tiny repeated updates | Candidate/partial device ownership; N11/N24/N25. Keep earned guest progression and visible completions. |
| A04 | Own PCM transport, queueing and host callback delivery with fewer copies, locks, wakeups and format conversions | Candidate; N25/N28. Measure producer starvation separately from delivery, latency and underruns. |
| A05 | Fix long-run resource/queue growth and runtime-caused pacing stalls once guest production has headroom | Unresolved acceptance investigation; N25/N28. Enlarging queues or stretching audio does not fix slow simulation. |

### Reset, media, loading, peripherals and persistence

| Item | Opportunity and useful replacement boundary | Position / catalog |
| --- | --- | --- |
| L01 | Let the selected fast execution owner run actual reset/IPL/BIOS and real device providers; remove duplicated owner glue | Candidate P01; N01/N26. No donor direct-title initialization or restored startup RAM. |
| L02 | Native DI read/decode/transfer jobs with buffered/asynchronous media work and proper completion/error publication | Candidate; title work parked. N26. Short reads/errors and real DMA visibility remain part of the contract. |
| L03 | Combine media-to-apploader/DOL/REL loading, relocation, code-generation validation and native binding | Partial integrated route exists; larger service parked. N06/N26. Dynamic RELs remain guest-loaded; a decomp is annotation, not fabricated execution. |
| L04 | Native EXI/card/RTC transactions instead of byte/register replay, with batched backing I/O and safe persistence | Candidate after cost evidence; N27. Use disposable cards for destructive checks, preserve source saves and validate fresh-process native reload. |
| L05 | Native SI/controller transactions and deadline-driven polling without excessive host/device queries | Candidate after cost evidence; N27/N37. Preserve response, hotplug/input state and required ordering. |

### Host code, compiler policy and optional title work

| Item | Opportunity and useful replacement boundary | Position / catalog |
| --- | --- | --- |
| H01 | Eliminate diagnostic payloads and repeated validation with no production reader; buffer logging/metrics without losing failure visibility | Candidate only if measured; N04/N28. Current profile does not identify debug polling as a dominant Card cost. |
| H02 | Consolidate allocation, reference counts, atomics, locks, serialization and transport under real ownership lifetimes | Candidate/partial owner publisher; N28. Keep external readers and true concurrency safe. |
| H03 | Compare built compiler profiles: LTO/PGO, inlining, code layout, vectorization, cold splitting and relevant optimization levels | Candidate; N07. Longer builds and larger output are acceptable. Assembly or native coverage counts are not runtime wins. |
| H04 | Optional host SIMD/assembly and architecture-specific kernels for demonstrated math/decode/mix/copy costs | Candidate; N07/N17/N19/N24. Explicit CPU/OS/ABI gates and working portable fallbacks are mandatory. |
| H05 | Control resource retention, staging pools, cache churn and long-run memory/handle growth across the complete selected pipeline | Candidate/acceptance; N21/N28. A suspected leak is not a diagnosed leak. Retain bounded trends, not speculation. |
| T01 | Reusable SDK/J3D/vector/animation/skinning services with version-identified bindings | Partial borrowed work exists; broader title checks parked. N03/N30. Keep shared mechanisms separate from title addresses/layouts. |
| T02 | Optional measured title-only search/actor/geometry kernels, after reusable system gains | Parked, deliberately last; N30. Existing donor actor-search comparison was small/load-sensitive, not a reason to hardcode it globally. |

## Donor comparison and replacement policy

Reuse frozen findings in [DONOR-COMPARISON.md](DONOR-COMPARISON.md) and existing
private source audits. Do not restart the research or assume BlueWake's title
addresses, frame rate, SDK variants or context layout are hardware contracts.

- **BlueWake/RecompCore/Aurora:** assess complete CPU/service, graphics and
  resource-lifetime pipelines. The whole-host audit at
  `G:/Temp/Codex/gcnllr/diagnostics/donor235-host/AUDIT.md` identifies real-reset
  seams and device/context work needed. A donor executable is not a deliverable.
- **SA2B:** retain its independent compiler, direct-call/REL, native scheduling,
  queued graphics and AX findings as alternative boundaries. Keep task/HUD/
  projection assumptions in a title package. The local audit is pinned to
  `5eddd260df8bd9684e3169c42c5d6daa9373e09a`.
- **lunchbox gcn-recomp:** compare its shared title/context/native-call,
  graphics and identity-specific DSP architecture; frozen audit pin
  `9b0a2fee1c1b3e5625c70b2b10c20c2d9a959d48`.
- **Dolphin and functioning LLE sources:** useful correctness/reference and
  mechanism leads for event scheduling, batching, memory, decoding and audio.
  New performance adoptions still need source inspection and built measurement;
  this checkpoint does not claim a new Dolphin audit or imported implementation.

GPL reuse and owner-authorized SA2B licensing are allowed; preserve provenance
and licenses. Evaluate alternatives by complete-runtime costs and contract
coverage rather than donor popularity or isolated microbenchmarks.

## How this becomes work rather than another list

1. Resume P00 only when the owner authorizes implementation. Fix the pending
   experiment binding and obtain the short comparable performance result.
2. Select the largest demonstrated obstacle. For each package, explicitly say
   which producer, private representation, consumers and bookkeeping it owns;
   what work disappears; and what the outside caller can still observe.
3. Prefer the substantial replacement or simplification over local repairs.
   Compatible changes may be tested as a labelled bundle. After two failed
   experiments, reconsider the boundary before more tuning.
4. Use the BIOS goal's short performance gate first. Qualify useful candidates
   against functioning LLE/reference substitutions and relevant mixed builds,
   then adjust and remeasure until both pass. Do not exhaustively test losers.
5. Retain real guest cadence, CPU/frame costs, PCM/underruns, advancing captures,
   source/binary/provider identities and machine load. Per-game neutral is
   acceptable; a reproducible regression cannot be offset by another game's
   gain. BIOS evidence does not establish Wind Waker or other-title performance.
6. Keep native saves safe and distinguish implemented, measured, qualified and
   promoted. Update central `beads-dvy.1.3`/`beads-dvy.1.1` and campaign
   `beads-2wy8.1`; reuse repository issue #1 for the BIOS problem.

This covers the current source architecture and known donor alternatives.
It cannot prove that no future profile will uncover another opportunity.
It does not mandate running every row, introduce a live switching requirement,
or reduce acceptance to the optimizations that are easiest to implement.
