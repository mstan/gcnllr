# GameCube optimization burndown

Owner checkpoint, 2026-10-28: **BIOS passes user validation. Wind Waker is next.**
Keep BIOS at the top as the accepted foundation; its remaining qualification
and speculative tuning are [deferred](DEFERRED-QUALIFICATION.md). The next
concrete work is direct Aurora texture-copy integration followed by a real-boot
Wind Waker owner playtest. Do not restart BIOS-only tuning to clear this table.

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
claims of speedup. Compatible rows may be implemented and measured as a bundle.

| Subsystem | ID | Work package | Priority / position |
| --- | --- | --- | --- |
| **BIOS** | **B01** | **Maintain the accepted real BIOS/Aurora foundation.** | **Owner validation passed; about34% measured renderer gain. Further BIOS-only optimization and expanded qualification deferred; no longer blocks Wind Waker.** |
| CPU/native execution | C01 | Complete direct native calls, returns and continuations; remove unnecessary trips through the owner/dispatch loop. | P1 - CPU476 real boot/Card478 passes,89M approved edges, exact images; measured mixed/neutral, not promoted. Reassess boundary costs before more dispatch tuning. |
| CPU/native execution | C02 | Replace complete SDK/font/GX/math operations with native work and batched outputs. | P1 - existing font/layout/GX HLE; new whole sampler483 matches55 AOT oracle cases and real Card484, no demonstrated speed gain; default remains reference. Target broader demonstrated costs next. |
| CPU/native execution | C03 | Qualify executable code and callable bindings once per relevant code generation/lifetime. | P2 - partial caches exist; REL extension parked. |
| CPU/native execution | C04 | Consolidate register, guest-time and checkpoint bookkeeping at required operation/event boundaries. | P1 - donor CPU passes partly adopted. |
| Graphics | G01 | Run transform -> geometry -> draw submission as one native service, avoiding GX encoding followed by immediate decoding/reconstruction. | P1 |
| Graphics | G02 | Reuse prepared state/shader/uniform/vertex work and fuse compatible draws without losing existing fusion. | P1 - previous replacement sink did not establish a win. |
| Graphics | G03 | Own packet/upload/submission/completion lifetime together; remove redundant copies, tiny worker handoffs and unnecessary fences. | P1 - substantial batching/completion work already implemented. |
| Graphics | G04 | Integrate direct Aurora EFB texture copies and reuse native/GPU conversions through valid writer generations and resource lifetimes. | P0 next - missing direct-renderer texture-copy support blocks title qualification. |
| Memory/ownership | M01 | Carry authoritative writer ownership and dirty ranges across CPU, DMA, GPU, textures and VI; eliminate repeated queries and ownership-ledger walks. | P1 - deferred copies/native VI substantially implemented; target remaining cost. |
| Memory/ownership | M02 | Publish required native-operation outputs once; eliminate private scratch traffic, duplicate preparation and intermediate copies. | P1 - staged/whole-call publication exists; broader consolidation open. |
| Memory/ownership | M03 | Organize allocation and buffer/staging reuse around actual resource lifetimes. | P2 |
| Loading/persistence | L01 | Optimize complete disc/module transactions: read -> DMA -> apploader/DOL/REL preparation -> validated native binding -> ready. | P2 - title work parked. |
| Loading/persistence | L02 | Consolidate EXI/card/RTC transactions, backing I/O and completion under one persistence owner. | P2 - retain native saves; include in BIOS only if material. |
| Audio | A01 | Consolidate native DSP task/protocol work, ARAM/AI progression and PCM production under coherent ownership. | P2 - native DSP HLE and static-DSP floor already exist. |
| Audio | A02 | Unify PCM lifetime, refill, queue/cursors and host notifications; remove redundant copies and wakeups. | P1 - distinguish slow guest production from host delivery defects. |
| Audio | A03 | Specialize whole native mixer/resampler/DSP operations when inclusive cost justifies it. | P3 |
| Scheduling/input | S01 | Finish earned-time, cached-deadline and dependency-only device service; avoid advancing unrelated systems at each access. | Already substantially implemented; assess remaining costs. |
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

## Next action

Complete **G04** for the first-class Aurora renderer, then connect the title
package to the current framework and prepare a real BIOS-to-Wind-Waker owner
playtest. Use existing native execution/save evidence and targeted checks for
changed behavior. Movement, camera, transitions, audio and save/reload provide
the next user-visible validation. Profile major costs on this actual route;
broader BIOS qualification is not a prerequisite.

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
