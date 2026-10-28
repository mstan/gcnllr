# Cooperating service candidate

2026-10-26: normal builds, actual GPU contracts and bounded real BIOS routes
pass. **Not performance/audio/endurance or title-qualified.** Builds are
authorized under load; keep runtime measurements separate and comparable.
Existing frozen comparisons are preserved, including failed candidates.

Two build selections implement the first cooperating replacement:

- `--service-stack independent`: independent audio, GPU, storage and real
  VI/SI cursors, with cached absolute deadlines. Only earned CPU cycles advance
  time. MMIO observes the relevant group; PI aggregate causes and debug state
  observe all groups. Actual field presentation observes audio/GX, while beam
  progress does not. Mutation invalidates the corresponding cached deadline.
- `--gx-copies streamed`: immutable GPU copy generations, bounded pooled
  staging and batched submission/mapping. RAM publication
  and PE token/finish effects retire in FIFO order. Early CPU/DMA observations
  materialize the exact token. Superseded tokens cannot retire replacements.
  Scheduled GPU service joins submitted work before more guest execution;
  host latency stalls the host rather than burning extra guest PE wait time.
  Unrelated draw assembly remains batched. Explicit drains, peeks and shutdown
  retain full completion barriers.

The cursor/deadline design adopts the pinned BlueWake host's independent-device
approach alongside its existing cycle-domain implementation. The native GPU
provider remains a substantial RecompCore/Aurora adaptation. This is **not** the
whole-host fork proposed in `diagnostics/donor235-host/AUDIT.md` in the private
work root. That broader execution/context adoption remains available.

## Build choices and floor

The candidate is selected at build time, with no live switching. For a fresh
title build, add `--service-stack independent --gx-copies streamed` to the
normal `native_title.py`/`ww.py build` arguments, using `--memory-mode guarded`.
The title framework pin must first identify the reviewed new implementation;
the current old pin has not been advanced to unqualified code.

For an incremental native host build, use `tools/recompcore_build.py` with the
existing verified `--firmware-native`/`--apploader-native` inputs, `--jobs 1`,
`--service-stack independent --gx-copies streamed --memory-cache visible`.
The streamed choice resolves the worker, cooperative-completion and resident
ownership group together. It requires Aurora and an observing CPU module.

`--gx-worker synchronous` additionally selects owner-thread FIFO translation
for the streamed group. Aurora's actual GPU/render worker remains active.
This removes the small owner/translation-thread handoff at each GPU quantum,
allows the stopped-writer texture memo within an entry, and retires that
entry's completed copy/PE effects before returning to guest CPU execution.
Both normal framework and title workflows retain the effective choice in
their receipts. The threaded alternative remains available. Neither choice
is promoted as a full-speed solution.

The opt-out is `--service-stack coupled --scheduler immediate --gx-copies eager`.
Software graphics, original native SDK bodies and AOT DSP remain independent
floor substitutions. Both service implementations remain in maintained source.
Exact-token completion was introduced in ABI9. The current graphics ABI is10,
adding native mixed scanout spans and deferred retirement. Rebuild graphics
providers and host together. Old binaries remain historical evidence. The
[optimization matrix](OPTIMIZATION-MATRIX.md) prepares comparisons; runtime
testing is currently deferred.

**The faster eager-memory CPU cannot use streamed copies yet.** The cold title
builder rejects this pairing before generation, and the host requires the
module's observing-memory contract. This candidate does not solve the cost of
per-access guards. Independent services with eager copies can separately use
the fast CPU. Coarser safe ownership checks/whole execution-provider adoption
remain possible next changes, selected from actual built measurements.

## Evidence and next checks

Private evidence: `G:/Temp/Codex/gcnllr/diagnostics/services285-pipeline`.
Four small executable contracts cover earned time/deadlines/dependencies,
memory ownership/replacement, idle FIFO progress, and ordered effects/errors.
Normal source builds and hidden actual-GPU contracts now pass. The first GPU
test caught a copy without a following PE command that was never submitted;
completed display-copy work now progresses without extra FIFO input.
Frozen286 passed that GPU check, but BIOS captures287 exposed delayed guest
progress: intro at field600 rather than the menu, cube at1100 rather than
Options. Zero interpreter/miss counters alone did not establish correctness.

Frozen288 software/coupled/immediate with common DSP HLE passes software pixel,
geometry/copy and failure contracts plus the BIOS route289. Frozen290's full
GPU boundary wait restores menu/Options progression in route291. Frozen292
narrows that boundary to join submitted work without flushing unrelated draw
assembly; actual GPU tests and BIOS route293 pass. Actual captures show the
menu at600 and Options at1100; source cards remain unchanged and all checked
routes have zero CPU/DSP interpreter execution or misses. Evidence for these
follow-ups is in private `diagnostics/services290-deadline` and
`diagnostics/services292-batched-deadline`. Pauses, shader startup and competing
load preclude treating their overall wall times as speed measurements.

Owner check294 fails: slow/crackly audio throughout, especially Memory Card,
and possible intermittent slowdown there. A read-only10.09-second sample295
on that screen records21.10 VI fields/sec, 0.352x guest-clock throughput,
11,252 PCM frames/sec against32,000 required,822 underrun requests, no dropped
frames and no RSS growth during this interval. System load varies40--62%.
It is actual simulation underproduction; queue enlargement cannot supply the
missing emulation work. This interval is not a matched baseline comparison.

Separate muted profile296 samples the owner in waits46.9% and the FIFO worker
in waits75.4%, with142,876 handoffs across1,316 presents. Owner-translation
candidate297 builds and passes actual GPU contracts. Brief paced Memory Card
checks299(threaded) and298(owner) reach19.56 and26.36 VI fields/sec, both well
below59.94 and both underrunning. Competing load and draw fusion differences
preclude a qualified comparative speedup claim. Actual captures show the
Memory Card screen; native execution counters stay clean and original cards
are preserved. A separate owner-path sample302 reduces wait attribution to
14.2%; firmware-native chunks dominate. The303 coupled/eager control also
fails at28.26 VI Hz and258 underrun requests in6.015s (route304). Merely opting
out of the new service group is not a sufficient fix. Do not ask the owner to
repeat a known failure.

`check_native_bios.py --menu memory-card --live-seconds 6` reproduces a bounded
paced hidden cadence/PCM/underrun check after the controller route. Its default
remains the original unpaced Options checkpoint route. Audible fidelity and
long-running stability still need owner/endurance evidence.

Next: finish the native-block adoption below and measure the built result,
then repeat a short owner check when useful. Title integration still requires a
compatible observing CPU (or a safely coarser ownership contract). Avoid a
broad automated campaign for issues a user check can resolve promptly.

Before promotion: real BIOS/controller route, native title/card-load/movement,
corresponding floor/mixed builds, then alternating rendered measurements with
the same CPU where compatible. Keep strict interpreter/miss counters, source
cards, actual framebuffers, guest cadence and audio evidence. Full speed,
39 updates/sec headroom, endurance, native save/reload and final pins remain open.

## Native firmware block adoption

`--firmware-blocks prepared` adapts BlueWake's generic native block parser and
label construction, replacing its lean-copy builder with PC-preserving copies.
Every original instruction effect and guest-PC store remains. A newly tighter
deadline refunds the same suffix and resumes the original next instruction
with precise charging. Unknown prepaid-state changes retain their original
bodies. No title addresses or synthetic cycles enter this transformation.

`reference` preserves the original static bodies. Both choices execute native
code; the ordinary native slow path for partial budgets is not interpreter
fallback or a live HLE/LLE provider switch. Preparation writes a separate
private tree and records parent receipt, donor/generator hashes and derived
source hashes. The normal host/title workflows carry the selected identity.

The focused executable comparison covers45,486 budget/deadline/refund cases,
checking complete state and callback PC/cycle observations. Candidate305
prepares35,338 blocks. Its full source build and real BIOS/audio route306 are
pending; no runtime gain is established. Evidence is retained under private
`diagnostics/services305-prepared-cpu`.

## Recovering the BIOS SDK caller group

### Native access and queued VI providers

`--firmware-services sdk --firmware-access spans` selects direct native MEM1
access for the existing BIOS caller group. `checked` retains the general-memory
implementation. Both prepare pending GPU memory before observation or writes,
notify the machine of stores, preserve physical write journals and invalidate
matching reservations. Aliases, MMIO, unsupported ranges and unaligned scalar
stores retain checked handling. Live instruction identities and operation cycle
bounds still govern admission; this does not add game-specific entry points.

`--gx-copies composed --gx-submission queued` extends batched copy encoding with
in-packet VI composition/conversion. CPU-owned spans are captured before return,
uploaded by the FIFO render worker, and composed with retained immutable GPU
generations. The same packet records conversion before presentation. Aurora's
bounded packets retain backpressure; no steady frame joins the worker merely
to publish scanout. Geometry changes drain before replacing the borrowed source
object. Actual CPU observations, ordered PE completion, explicit GPU peeks and
shutdown still wait for the required work and propagate errors.

`batched` retains the previous submission implementation; `segmented` retains
the original floor. Whole/sliced ownership and checked/spans firmware access
remain separate build choices. Defaults remain segmented/checked pending
qualification. The actual-GPU fixture exercises transient caller buffers,
repeated composition, geometry changes, partial CPU ownership and byte-accurate
observations on both paths. BIOS benchmark endpoints include a GPU scanout
observation before the final sample; unfinished frames are not credited.

The earlier near60-Hz BIOS path used the maintained `src/cpu/ipl_math.c`,
`ipl_gx.c` and `ipl_font.c` providers. The current firmware-native route does
not call them; enabling the title module's SDK providers does not cover BIOS
code. Several recovered entries lie in the sampled firmware hot areas.
This is a source finding; its throughput contribution still needs measurement.

`tools/firmware_services.py` prepares those algorithms against the current CPU
ABI, with sized resident-memory observations, owner write callbacks and FIFO
byte submission. The bridge admits a whole operation only when it fits the
remaining CPU/device window. Font layout has a read-only variable-cost planner.
Live code identities and original input guards remain, with native-body
fallback for rejected calls. Only uncharged translated block entries receive
hooks, avoiding duplicate instruction charges. All17 eligible entries are
present in the current firmware generation.

The maintained ROM-free math/GX/font caller checks now execute the adapted
providers against the current CPU ABI. These and hook-position checks pass.
Private candidate307 compiles six changed chunks against the original native
archive, retaining the current graphics/audio composition. It is isolated from
the healthy305 build's source closure. It has not yet passed a real BIOS route
or established performance/audio improvement. Normal build selection and
provider comparisons remain required before promotion.

A quick dispatch-only subset308 uses the existing original firmware archive,
so it does not wait for the six hooked chunks. Actual route309 executes9.44M
SDK-provider calls and reaches the menu at600 and Memory Card at1100, with
zero CPU/DSP interpreter execution or native misses and an unchanged source
card. Its6.032-second paced interval still fails at27.02 VI Hz and258 underrun
requests. This does not qualify a gain. Profile310 of that subset still shows
broad native firmware cost and11.5% wait samples. Source inspection also finds
the principal BIOS idle loop already fast-forwards stable-RAM polling within
its native window; an additional blind polling bypass is not justified.
Full source-hook coverage and normal integration are still pending. Keep the
negative subset evidence separate from the unmeasured full-group candidate.

Follow-up312/315 completes source hooks and measures38.65/37.90 VI Hz versus
original control314 at30.42. All still underrun; normal-speed qualification is
open. Build-selected SDK wiring, source-manifest integrity and adapted native
caller checks pass in the isolated source checkout. Private317 then shares the
existing fixed CPU/MEM1 module with six optimized firmware chunks, reaching
44.05 VI Hz with240 underrun requests in6 seconds. It passes actual reset/BS1,
menu/card control and clean native counters. Complete318 is building the same
pipeline across firmware and adding its native owner-boundary loop. Code/data
initialization remains the real boot sequence, with physical24-MiB memory and
retail apploader precedence; no donor title startup runs during BIOS checks.
The original native bodies and caller rejection path remain available. This
is a substantial native CPU adoption, not a polling bypass or a speed pass.
