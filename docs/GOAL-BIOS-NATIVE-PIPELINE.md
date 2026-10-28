# BIOS native pipeline: establish performance first, then qualify correctness

Owner checkpoint, 2026-10-28: **BIOS passes user validation; this BIOS-only work
order is superseded. Move on to Wind Waker.** Preserve the accepted Aurora
baseline. The remaining qualification and experiments are explicitly deferred
in [DEFERRED-QUALIFICATION.md](DEFERRED-QUALIFICATION.md). The historical goal
below does not authorize another BIOS campaign before game integration.

## Objective

Make the real GameCube BIOS, especially its Memory Card screen, consistently
smooth by replacing repeated execution, memory and graphics work with a
consolidated native service pipeline in `F:\Projects\gcnllr`. Keep Wind Waker
parked during this goal.

The owner explicitly wants a few short performance checks first, followed by
correctness qualification and adjustment until both pass. Do not spend a long
contract-testing campaign qualifying a candidate that has not demonstrated
useful built runtime performance. An early performance pass is provisional;
it does not authorize promotion or establish correctness.

Remove repeated work across subsystem boundaries. More native coverage, cheaper
individual callbacks, successful builds and lower component counters do not
establish completion.

The execution order is mandatory: **implement a substantial native replacement
-> run short matched performance checks -> qualify correctness -> fix and
remeasure until both pass**. Keep early candidates experimental. Performance
testing comes first; shipping an incorrect fast path is not an acceptable end
result.

## Starting point and authority

- Continue existing work; audit unfinished experiments before treating them as
  validated or enabling them by default.
- Follow `../xboxllr`/`../xboxlle`, `F:\Projects\recomp-template` and this
  repository's HLE/LLE and portability requirements.
- Work solo. Substantial donor reuse, replacement of our internals and changes
  to internal APIs are authorized. Backward compatibility is not required.
- Track the owning work centrally under `beads-dvy.1`, with BIOS follow-up
  `beads-dvy.1.3`, existing implementation work `beads-dvy.1.1` and optimization
  campaign `beads-2wy8.1`. Reuse [gcnllr#1](https://github.com/mstan/gcnllr/issues/1).
  Claim/update the appropriate issue when implementation starts; this document
  does not itself start a build, benchmark or implementation campaign.
- Preserve source saves and owner settings. Use disposable card/profile copies.
  Mute automated runs while retaining audio emulation. Owner handoffs use a
  normal window with normal audio and live controls.

## 1. Select and implement a substantial replacement

Freeze a reproducible current baseline. Isolate steady-state Card execution
from startup, navigation, shader compilation and diagnostic captures. Use
existing evidence and the smallest additional profile needed to select the
largest demonstrated execution, renderer or synchronization cost, including
relevant worker threads. Whole-boot counters cannot identify a steady-state
Card bottleneck.

Evaluate complete BlueWake/RecompCore/Aurora execution and service pipelines
before preserving our current design. Replace or consolidate expensive
cooperating operations: BIOS/SDK execution, memory preparation and dirty
publication, draw preparation, resource management and graphics submission,
as justified by measurements.

Execute whole native operations where their caller contracts permit it. Do
not merely compile the same repeated emulation algorithm. Remove duplicate
checks, notifications, intermediate representations, copies and synchronization
when the replacement can own those responsibilities once. Allow one HLE
provider to replace several LLE systems. The fast implementation need not
traverse expensive reference machinery or preserve existing internal APIs.

Prefer reusable GameCube improvements. Keep necessary BIOS-specific function
recognition explicit and content-identity checked. Preserve useful existing
optimizations, the window-resize correction, portable fallbacks, licenses and
native saves.

Build and measure a coherent package promptly. Do not first exhaustively prove
each internal change. Retain enough basic checks to establish that the candidate
really boots, advances, renders the intended workload and reports failures.

## 2. Run a small, decisive performance gate first

Use frozen baseline/candidate binaries, the same real-reset route, copied card,
scene, rendering features and audio emulation. Record source/binary/provider
identities and machine load. Reserve the shared benchmark slot and do not build
during measured intervals. Do not impose an automatic CPU-busy cutoff; label
load differences and inconclusive results honestly.

The initial gate consists of:

1. **Card throughput:** two alternating A/B pairs, reversing order for the
   second pair, each measuring 360 actual guest VI fields after the Card page
   is established. Render the actual workload and emulate audio. Measure guest
   fields/cycles, host CPU cost and frame times separately from presentation.
2. **Independent menu check:** one matched Options A/B throughput pair to catch
   an obvious regression outside the target screen.
3. **Paced delivery:** a short 20-second Card check for each provider, with a
   separate resume/refill warmup. Measure guest cadence, produced PCM,
   underruns, dropped PCM and frame-time tails. Do not infer audible quality
   from a dummy sink.

Retain actual framebuffer captures, advancing execution evidence and CPU/DSP
interpreter/miss counters. These are quick workload-integrity checks, not full
correctness qualification. Native batching can legitimately change internal
operation counts; it cannot skip required visible or simulated work.

Target at least **1.30 times normal guest throughput**, approximately 77.9 NTSC
fields/sec, on the rendered unpaced Card benchmark, plus normal paced cadence
and clean steady-state audio. Interpret unpaced audio production per guest
field separately from paced host delivery. Options must be neutral or positive;
do not trade a reproducible regression there for a Card gain.

Run the Card throughput check first. If it clearly loses or cannot establish a
useful improvement, stop that candidate's test sequence, record the result and
revise the implementation. Do not spend the remaining test budget qualifying a
known loser. Small gains may be retained as experimental building blocks, but
they do not satisfy the performance gate or justify a long correctness campaign.

If the package does not approach the required outcome, revisit its ownership
boundary or donor pipeline before investing in exhaustive correctness tests.
Do not turn an inconclusive measurement into a win. Obtain only the additional
samples needed to resolve a useful implementation decision.

## 3. Prove correctness, adjust, and remeasure

Once the package demonstrates the required performance, qualify its exercised
contracts against the functioning reference/LLE replacements. Validate observable
results, memory effects, interrupts, ordering, callbacks and required timing.
Internal algorithms, scratch state and bookkeeping may differ.

Preserve actual reset/IPL/BIOS through one integrated machine state, real menu
rendering and input, device behavior and native memory-card persistence. CPU
execution remains static/AOT. Accepted routes require zero CPU/DSP interpreter
execution and unresolved native misses. Identify native DSP HLE accurately;
zero DSP instruction counters are not evidence of microcode-AOT execution.

For behavior changed in this work, retain functioning build-time reference/LLE
replacements and exercise representative mixed configurations. No live switching
is required. Correctness does not require linking or executing the floor inside
the fast provider. If a narrow interface forces repeated work, a larger HLE
provider may own its consumers behind a wider observable contract.

Use bisection to isolate package failures or meaningful contributors where useful.
Fix correctness defects and rerun the short performance gate after material
changes. Continue this cycle until performance and correctness pass together.
Do not adopt a fast but incorrect candidate or a correct candidate that misses
the performance outcome. After two unsuccessful improvement experiments,
reconsider the replacement boundary rather than accumulating local tuning.

## 4. Final acceptance and owner handoff

- Sustain normal guest cadence, approximately 59.94 NTSC fields/sec, during at
  least ten minutes on the animated Memory Card screen, with responsive controls
  and normal audio.
- Demonstrate entry/exit and navigation through the other BIOS screens without
  introduced regressions. Exercise resize, maximize and restore while display
  copies remain correct and resources remain valid.
- Record zero steady-state audio underruns or dropped PCM frames and no
  recurring runtime-caused frame-pacing stalls. Report startup, shader and
  transition stalls separately; an average cadence alone is insufficient.
- Confirm at least 1.30 times normal guest throughput in the reproducible rendered,
  unpaced Card benchmark with audio emulation enabled after correctness fixes.
- Do not alter guest clocks, skip simulation/rendering, reduce the required
  workload or use interpolation to conceal slow execution.
- Validate changed contracts, reference/mixed builds and native save/reload on
  copies without damaging existing saves. Save-state backward compatibility is
  not required.
- Retain raw A/B measurements, source/binary/provider identities, settings,
  logs, actual framebuffer captures and advancing native-execution evidence.
  Record passed, failed and unverified checks explicitly.
- Finish with the validated build open in a normal window with normal audio and
  live controls for owner playtesting. Do not close or interrupt that playtest.

Continue until the user-visible outcome is achieved. A partial gain, a successful
build, a native coverage increase or an unmeasured architectural rewrite does
not complete this goal. Report remaining defects honestly and retain the evidence
needed to resume; do not silently weaken acceptance criteria.
