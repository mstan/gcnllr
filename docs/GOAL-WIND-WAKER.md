# Full-speed Wind Waker through substantial shared-runtime adoption

Complete the generalized GameCube runtime in `F:\Projects\gcnllr` and its first
validation title in `F:\Projects\windwakerrecomp`. This goal supersedes the older
handoff in this file. Follow the current global outcome-prioritization rule,
`F:\Projects\recomp-template`, and the successful architecture of
`F:\Projects\xboxlle` / `xboxllr` where available.

## Outcome

Deliver smooth, controllable Wind Waker through our own integrated runtime,
with real BIOS boot, correct rendering, normal audio, native memory-card
persistence and measured performance headroom. Make the fastest validated,
coherent provider configuration the normal build. Wind Waker validates a
reusable GameCube system; a standalone donor executable does not satisfy this
outcome.

## Change the approach

Prioritize substantial adoption or replacement of complete cooperating
BlueWake/RecompCore/Aurora execution and service pipelines. A substantial fork
is authorized. Adapt their contracts and replace our current internals where
that removes structural overhead. Existing machinery has no preservation
requirement beyond required behavior and explicit caller contracts.

Evaluate CPU/native REL execution, scheduler/context/idle and event delivery,
GPU submission and memory ownership, and audio as cooperating systems. Use
other public donors, including SA2B, to distinguish reusable mechanisms from
title-specific assumptions. Preserve provenance and applicable licenses;
previously authorized GPL and PolyForm Noncommercial reuse remains authorized.

Use the smallest additional measurement that selects a useful implementation.
Choose a coherent implementation slice, integrate it, and measure actual built
gameplay promptly. After two unsuccessful improvement experiments, reassess the
architecture before further tuning and pivot within the authorized scope.
Keep supporting tools, documentation and test matrices proportionate. Reuse
existing evidence and QA rather than repeatedly rebuilding the same evidence.

## Required architecture

- Preserve actual reset/IPL/BIOS -> disc detection -> retail apploader -> DOL
  and dynamically loaded REL execution through one integrated machine state.
  Preserve BIOS controls, rendering and audio while replacing internals.
- Execute accepted routes with static/AOT native code, zero CPU/DSP interpreter
  execution and zero unresolved native misses. Development fallback may assist
  coverage discovery. No particular old CPU implementation is required.
- Maintain functioning LLE implementations for behavior replaced by HLE.
  At build time, each HLE provider must be replaceable by its corresponding
  one or more LLE implementations. Representative mixed configurations must
  function, although slower. No live switching or cross-build save-state
  compatibility is required.
- Define compatibility through caller-visible results, memory effects,
  interrupts, ordering and required timing. HLE may own several subsystems,
  use substantially different internals and skip unobservable work while
  satisfying that contract. Keep useful optimizations; avoid unnecessary LLE
  bookkeeping in the selected HLE path. Do not silently weaken the contract
  to reproduce a donor's speed.
- Treat GPU residency and CPU memory observation as one cooperating contract.
  Avoid unnecessary GPU-to-CPU-to-GPU transfers. Supply correct bytes when a
  supported CPU, DMA, device or debug consumer actually observes them, and
  preserve required completion ordering. An eager CPU cannot silently be
  paired with deferred GPU copies; implement and build-check compatible groups.
  Handle overlapping CPU writes, aliases, resource replacement and lifetime
  explicitly. Do not globally assume that RAM is current or that a GPU copy
  will never be read by the CPU. Keep title-specific assumptions in optional
  title bindings rather than making them shared-runtime guarantees.
- Give scheduling first-class consideration. Evaluate complete donor scheduler,
  context, idle and device-event systems when they remove measured overhead.
  Internal dispatch counts, host turns and old implementation boundaries are
  replaceable. Preserve required guest behavior, event ordering, input response,
  audio production and normal simulation cadence.
- Put reusable mechanisms in the framework. Keep game-specific addresses,
  object layouts and knowledge in title bindings/packages; keep title-specific
  acceleration minimal, optional and justified by measurements. Use the verified
  Wind Waker decompilation for annotations.
- Preserve native game saves, original media, firmware and user settings. Use
  disposable card copies for destructive QA. Retain portable host fallbacks
  and existing ordered-readback/terminal-error correctness fixes.

## Starting evidence and first action

The completed isolated CPU comparison200--203 averages **19.707 -> 25.196 actual
updates/sec**, a **27.85% improvement**, under varying external load. Normal
speed is approximately 30 updates/sec; required headroom is approximately 39.
Audio still underruns. The faster eager CPU185 and deferred/resident graphics
require different memory guarantees; their efficient combination is unfinished.

Donor actor-search ON/OFF runs212--215 differ by only 1.24% on average, so that
optional title hook is not an established solution to the performance gap.
Native DSP and software-graphics substitutions pass bounded integrated routes;
those checks do not establish sustained performance or exhaustive correctness.

Before starting another build or experiment, audit the existing local changes,
receipts and any still-running jobs. Read `STATUS.md` and the performance and
provider-substitution documents under `docs`; consult actual build/QA receipts
under `G:\Temp\Codex\gcnllr`. Resolve the status of normal build217 before
starting a competing heavy job. Preserve source-frozen comparison candidates
and useful correctness work. Treat historical notes as evidence to verify,
not current source or acceptance identities.

Later private compositions exercise qualified I4/Z16-to-IA8 GPU views, a
batched scheduler and guarded or host-page-publication memory providers.
Strict routes228,230 and234 reached gameplay without interpreter execution
or unresolved misses. These are functional checks, not new throughput
qualifications. Whole-page publication still causes many readbacks; the
single-step padding experiment231/232 is rejected/deferred and must not be
promoted. Verify the retained receipts before reusing any candidate.

Then select the largest demonstrated obstacle and implement the substantial
cooperating provider change that addresses it. Work solo by default; use a
subagent only if independently useful, nonduplicative and free of resource
contention. Keep heavy builds and performance runs serial, and check storage
load before bulk work. Keep automated tests muted with audio emulation enabled.

## Implementation burndown

Use this as an outcome checklist, not a requirement to preserve today's
subsystem boundaries. Reorder work when measurements identify a larger
obstacle, and record what was adopted, replaced, deferred and measured.

1. **GPU ownership and memory consumers:** adopt the cooperating donor
   resource/copy/texture pipeline and the CPU/device observation mechanisms
   needed to keep results GPU-resident. Remove avoidable readbacks while
   preserving actual CPU-visible bytes, writes and required completions.
   Measure readback time and actual gameplay throughput together.
2. **Scheduler, contexts and events:** evaluate adopting the whole donor
   execution/service group, including idle handling and audio/GPU delivery.
   Adding real reset/IPL/apploader support to a substantial BlueWake-derived
   host is authorized if it provides the better integrated architecture.
   Do not reinitialize or manufacture guest state at the firmware-to-title
   transition. Retain functioning LLE replacements for the replaced group.
3. **Native CPU, REL and memory execution:** remove measured dispatch,
   address-translation, binding and cache overhead using compatible donor
   mechanisms or replacement internals. Preserve live REL identity,
   relocation, invalidation and native miss reporting.
4. **Audio and delivery:** integrate the selected native/HLE DSP and audio
   services with scheduling so normal simulation produces and delivers
   continuous audio. Fix the cause of starvation rather than concealing slow
   simulation with buffering, resampling or presentation changes.
5. **Normal workflow and qualification:** promote the fastest correct
   composition through the supported framework/title build, exercise its LLE
   and mixed replacements, and complete all acceptance gates below. Report
   actual gains and remaining bottlenecks rather than implementation counts.

## Acceptance

1. Sustain normal guest simulation speed for at least **ten minutes** of
   representative controllable 3D gameplay, including movement, camera changes
   and area transitions.
2. Demonstrate at least **1.30x normal guest throughput** in a reproducible,
   rendered, unpaced gameplay benchmark with audio emulation enabled: about
   **39 actual updates/sec** for the 30 Hz workload. Compare matched workloads
   with BlueWake where practical and record machine load and remaining mismatches.
3. Measure guest cadence independently of host presentation. Interpolation,
   altered guest clocks, dropped simulation or reduced workloads must not
   conceal slow execution. HLE scheduling freedom does not waive this gate.
4. Demonstrate stable normal-speed frame pacing and normal audio with no
   steady-state underruns. Report loading/transition stalls separately.
5. Validate native memory-card save and fresh-process reload while preserving
   existing saves.
6. Exercise each adopted HLE provider's corresponding functioning LLE
   replacement and representative mixed builds through contract comparisons
   and real boot/gameplay checks. Keep validation focused on changed contracts;
   do not require exhaustive console perfection before integrating useful HLE.
7. Make the selected implementation reproducible through the normal framework
   and title build/run/QA workflow, including source identities, provider
   selections and title framework pins. Commit and push validated changes.
8. Retain reproducible logs, actual framebuffer captures, advancing execution
   evidence, interpreter/miss counters, guest throughput, frame times and audio
   measurements. Report remaining defects and unverified scope honestly.
9. Finish by launching separate normal windows showing our real BIOS menu and
   controllable Wind Waker through our infrastructure, with normal audio.

Continue implementation and validation until this integrated outcome is
achieved. Research, scaffolding, compilation, component tests, native coverage,
partial boot, isolated micro-optimizations or a donor demonstration do not
complete the goal. Report progress through changes in delivered behavior,
performance and remaining acceptance gaps.
