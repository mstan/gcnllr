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
title build, declare `"service_stack": "independent"` and `"gx_copies":
"streamed"` in the title's `build.selections` (block-native titles also declare
`"memory_mode": "guarded"`), or pass each as `tools/title.py build --selection
NAME=VALUE` for one recorded, unreleasable build. There is no title-specific
build entry.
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

Private evidence: `<local-workspace>`.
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

The GameCube Menu title retains `qa/check_native_bios.py` for this historical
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

IPL-specific provider bodies and their historical observations now live in
[GameCube Menu](https://github.com/mstan/gamecube-menu-recomp).
