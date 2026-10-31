# GameCube optimization burndown

Owner checkpoint, 2026-10-28: **BIOS passes user validation. Wind Waker is next.**
Keep BIOS at the top as the accepted foundation; its remaining qualification
and speculative tuning are [deferred](DEFERRED-QUALIFICATION.md). Direct Aurora
texture-copy integration and the first real-boot Wind Waker playtest are now
complete. The owner reports a solid presentation with some crackle and slowdown;
normal-speed audio and execution headroom remain open. Do not restart BIOS-only
tuning to clear this table.

Implementation and runtime tests resumed under the owner's burndown goal.
Owner-directed adoption: make direct Aurora the first-class default, remove
the legacy packet renderer from the fast build, and use the owner for broad
visual/audio validation after focused technical checks. LLE substitutions remain
required. Default selection is not a claim of completed speed qualification.
**BIOS is the accepted first deliverable; Wind Waker is the next deliverable.**

Each row is a complete operation or cooperating service package. Move or widen
its runtime boundary as useful: one native HLE provider may own several LLE
systems, their private data and their consumers. Existing APIs and intermediate
representations are replaceable. Keep functioning build-time LLE substitutions
and the required caller-visible results, memory, ordering, timing and persistence.

P0 = BIOS first. P1 = strongest current follow-on leads. P2 = subsequent
assessment. P3 = conditional on demonstrated cost. These are priorities, not
claims of speedup. The resumed owner goal requires solo work. Keep one serial
measurement/disposition gate at a time, freeze each candidate and review its
built evidence separately; file a PR for a qualified adoption or record failure,
neutral results or deferral in central Beads. Historical validator/NEXT_ITEM
handoffs below describe the earlier delegated workflow, not permission to spawn
agents. An evidence-backed pivot does not close unimplemented parts of a row.
PR creation does not authorize merging. Larger native boundaries remain encouraged.

| Subsystem | ID | Work package | Priority / position |
| --- | --- | --- | --- |
| **BIOS** | **B01** | **Maintain the accepted real BIOS/Aurora foundation.** | **Owner validation passed; about34% measured renderer gain. Further BIOS-only optimization and expanded qualification deferred; no longer blocks Wind Waker.** |
| CPU/native execution | C01 | Complete direct native calls, returns and continuations; remove unnecessary trips through the owner/dispatch loop. | DOL/REL native calls and continuations active in the current title; zero misses on the bounded boot/gameplay route. Further work needs measured boundary cost. |
| CPU/native execution | C02 | Replace complete SDK/font/GX/math and compiler-ABI operations with native work and batched outputs. | Assessed: whole GPR transfer experiment is deferred/unpromoted (beads-dvy.1.4). Full normal build542 did not reproduce the partial gain:23.54 baseline vs23.08 candidate updates/sec under differing load, neutral/inconclusive. Both provider routes work; accepted runtime/defaults restored. Native SDK operations remain active. See [disposition](C02-ASSESSMENT.md). |
| CPU/native execution | C03 | Qualify executable code and callable bindings once per relevant code generation/lifetime. | Observed live REL bindings active; loader metadata/code invalidation retained. Further lifetime work is conditional on measured cost. |
| CPU/native execution | C04 | Consolidate register, guest-time and checkpoint bookkeeping at required operation/event boundaries. | Assessed; standalone admission package deferred/unpromoted (beads-vkf3). Focused contract and real checked-provider route pass. ABBA518 establishes no useful gain under varying load; accepted runtime restored. See [disposition](C04-ASSESSMENT.md). |
| Graphics | **G01** | **Run transform -> geometry -> draw submission as one native service, avoiding GX encoding followed by immediate decoding/reconstruction.** | **SDK/call candidate595 neutral and unpromoted:18.04 vs18.21 updates/sec under65-68% CPU load. Further tuning of that experiment stopped. Profile616 is CPU-heavy and dispersed; full typed graphics/FIFO removal remains open, deferred while the wider service package is measured. beads-dvy.1.6 stays open. See [evidence](G01-ASSESSMENT.md).** |
| Graphics | G02 | Reuse prepared state/shader/uniform/vertex work and fuse compatible draws without losing existing fusion. | P1 - previous replacement sink did not establish a win. |
| Graphics | G03 | Own packet/upload/submission/completion lifetime together; remove redundant copies, tiny worker handoffs and unnecessary fences. | P1 - substantial batching/completion work already implemented. |
| Graphics | G04 | Integrate direct Aurora EFB texture copies and reuse native/GPU conversions through valid writer generations and resource lifetimes. | Implemented: GPU502 contracts and guarded real-boot ww505 route pass. Native texture reuse exercised; owner says overall solid, with audio crackle/slowdown. Sustained speed/headroom remains open. |
| Display | **G05** | **GPU-resident high-resolution presentation: share immutable native draw jobs, upload only changed sources, and rasterize enhanced output on the GPU with bounded intermediates.** | **P1, pending: beads-dvy.1.5. Owner requires 16x internal resolution at full speed with headroom on this PC; 32x/64x desired. Preserve exact native/guest-visible results and a portable fallback. See [scope and gates](GPU-HIGH-RESOLUTION-RENDERING.md).** |
| Memory/ownership | M01 | Carry authoritative writer ownership and dirty ranges across CPU, DMA, GPU, textures and VI; eliminate repeated queries and ownership-ledger walks. | P1 - deferred copies/native VI substantially implemented; target remaining cost. |
| Memory/ownership | **M02** | **Own register/data/memory publication across whole native operations; eliminate private scratch traffic, duplicate preparation and intermediate copies.** | **Active: beads-dvy.1.8. Coarse protected-page probe659 rejected:1,252 timed materializations/250 updates. Exact-byte owner665 passes163,728 bounded comparisons; host672 builds and full CPU668 is building. No speed result/adoption yet; original guarded/native floor retained. See [assessment](M02-ASSESSMENT.md).** |
| Memory/ownership | M03 | Organize allocation and buffer/staging reuse around actual resource lifetimes. | P2 |
| Loading/persistence | L01 | Optimize complete disc/module transactions: read -> DMA -> apploader/DOL/REL preparation -> validated native binding -> ready. | P2 - real reset/apploader/DOL/live-REL path works; measure load and transition stalls separately. |
| Loading/persistence | L02 | Consolidate EXI/card/RTC transactions, backing I/O and completion under one persistence owner. | P2 - retain native saves; include in BIOS only if material. |
| Audio | A01 | Consolidate native DSP task/protocol work, ARAM/AI progression and PCM production under coherent ownership. | P2 - native DSP HLE and static-DSP floor already exist. |
| Audio | A02 | Unify PCM lifetime, refill, queue/cursors and host notifications; remove redundant copies and wakeups. | P1 - distinguish slow guest production from host delivery defects. |
| Audio | A03 | Specialize whole native mixer/resampler/DSP operations when inclusive cost justifies it. | P3 |
| Scheduling/input | S01 | Finish earned-time, cached-deadline and dependency-only device service; avoid advancing unrelated systems at each access. | Wider619 bundle assessed/unpromoted: native turns fall53%, but rendered ABBA624 gives27.34 control vs26.96 candidate updates/sec with mixed pairs. No useful gain; defer more quantum tuning. Original independent domains retained. See [assessment](S01-ASSESSMENT.md). |
| Scheduling/input | S02 | Replace qualified guest idle/poll/context scheduling with native wait/event/context operations. | P2 - Card VBEAM polling is not a current lead. |
| Scheduling/input | I01 | Cache controller reports and batch native SI/input transactions at required sampling intervals. | P3 |
| Supporting infrastructure | D01 | Let diagnostics/recording consume owned observations without redundant serialization or unused per-instruction payloads. | P3 - debug polling is not a demonstrated Card bottleneck. |
| Supporting infrastructure | H01 | Compare built native compiler/layout/LTO/PGO and optional host-kernel profiles with portable fallbacks. | P2 - runtime benefit must be measured. |
| Supporting infrastructure | R01 | Reuse verified shader/pipeline/conversion/startup preparation; remove cache churn and unbounded resource retention. | P3 - separate cold stalls and long-run defects from steady throughput. |
| Substantial reuse | X01 | Compare complete BlueWake/RecompCore/Aurora, SA2B and lunchbox service/runtime adoption for every major package; replace our internals when that removes the most work. | Cross-cutting assessment - full runtime-boundary replacement is allowed. |

The ownership packages include CPU-visible copy observations and GPU-native
consumers: demanded bytes must remain correct, but HLE need not continually
recreate private LLE state. No live switching or cross-build save-state
compatibility is required. Title-specific actor/search/geometry acceleration
stays optional, last, and confined to title packages.

Owner addition, 2026-10-30: G05 applies the
`C:/Users/Matthew/Desktop/GPU-HIGH-RESOLUTION-RENDERING-GUIDE.md` directive.
G01-G04 and the ownership rows support it, but they did not previously specify
the internal-resolution targets or scale-invariant CPU/upload contract. Do not
mark G05 implemented merely because Aurora already draws on the GPU. BIOS stays
first in this table as the accepted foundation; G05 does not reopen BIOS-only
tuning or authorize an HD test matrix during another item's qualification.

## Next action

C02's independent validator verified restoration/disposition and explicitly
released **NEXT_ITEM: G01** in private release546. C04 and the GPR transfer
experiment remain unpromoted, without optimization PRs. G01's SDK experiment
has a neutral measured disposition and CPU-heavy follow-up profile; defer its
unimplemented typed-job work rather than repeating local admission tuning.
S01's wider bundle also has no useful measured gain despite53% fewer turns.
Move the serial assessment to **M02**, native CPU/MEM1 operation ownership
(`beads-dvy.1.8`): inspect exact already-sampled native instructions before
choosing a wider provider replacement. See [assessment](M02-ASSESSMENT.md).
Keep accepted framework `f07bfb9`, title `8aee768` and build
`G:/Temp/Codex/gcnllr-ww504` as controls. Full542's23.54 baseline/23.08 candidate
updates/sec establishes neither normal30Hz nor clean audio. Do not repeat GPR
tuning or inherit the partial533 lead as a full-build win. Prefer one coherent
native CPU/MEM1 replacement selected by built-code evidence, then a short
rendered A/B. Full native graphics-preparation/submission remains open.
G05 remains queued. The owner's2026-10-30 work-ahead policy permits useful
isolated preparation of remaining items if test capacity is unavailable,
while their prepared/built/tested/accepted states and independent serial
measurement/disposition gates remain separate. Preserve original saves and
the accepted BIOS; broader BIOS qualification is not a prerequisite.

## Superseded BIOS work order

Finish **B01** through first-class direct Aurora adoption. Earlier scalar,
local-SDK and complete-GX-leaf packages were neutral or slower; strict-to-bounded
layout ownership gave only a small partial gain. Profile428 selected graphics
preparation. Native command/geometry/resource batching now bypasses the old
packet/state/vertex pipeline; cold shader draw loss and repeated palette-load
side effects are fixed. Focused GPU467 and real Card468 pass their short routes.
Default466 reaches60.63/62.77 versus packet46145.81/46.26VIHz (about34% gain).
The owner passed broad visual/audio validation in the normal-window handoff.
Do not run an exhaustive automated menu campaign first. Normal native clocks,
DSP audio and zero interpreter/miss counts are retained. Remaining B01 work is
sustained smoothness/headroom, any owner-reported defects, persistence and
current provider substitutions. Complete native draw preparation before GX
encoding, wider BIOS execution/memory ownership and other rows remain open;
this renderer change does not close those rows by association.

BIOS acceptance remains the [existing goal](GOAL-BIOS-NATIVE-PIPELINE.md):
real reset/IPL/BIOS; static/native accepted routes; at least 1.30x rendered
unpaced throughput with audio emulation; sustained normal cadence, responsive
controls and clean audio; correct saves and functioning provider substitutions.
Do not conceal slow simulation or accept a regression to gain elsewhere.

The [supporting audit](SUBSYSTEM-OPTIMIZATION-AUDIT.md) retains the detailed
opportunities, implementation evidence, failed experiments and donor findings.
The [A/B catalog](OPTIMIZATION-MATRIX.md) contains test recipes, not a mandate
to run every case. Tracking: `beads-dvy.1.3`, `beads-dvy.1.1`, campaign `beads-2wy8.1`.
