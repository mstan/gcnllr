# S01: observable-event scheduling

Status, 2026-10-31: **wider617 host619 builds,48 bounded VI comparisons pass,
and rendered ABBA624 establishes no useful performance gain. Unpromoted.**
Keep the original independent-domain provider and accepted controls. Further
coalescing work is deferred pending a demonstrated cost; native CPU/MEM1 dataflow
is the next serial assessment under beads-dvy.1.8. G01 typed jobs stay open.
BIOS acceptance and production defaults are unchanged.

## Existing evidence

Retained rendered Wind Waker560 samples show about4,805-4,813 native execution
turns per game update, averaging3,365-3,372 guest cycles per turn, despite the
16,384-cycle CPU cap. The same samples show about1,826-1,827 DSP engine updates
per game update. These are counts, not attribution of CPU cost or a measured
optimization benefit. Evidence: private H/g01-existing-turns591.json, where H is
`G:/Temp/Codex/gcnllr/diagnostics/services356-critical-path`.

The independent-domain scheduler already caches deadlines and advances only
required dependencies. Its current video deadline is nevertheless every beam
halfline; GPU12,288-cycle and DSP12,600-cycle private service quanta also divide
CPU turns. Replacing the scheduler again without addressing those providers
would retain the same fragmentation.

## Prepared coherent replacement

Private600 replaces the cooperating video deadline and empty-beam work. It
calculates the next field, actual SI poll, display-status latch or required
interrupt reassertion, rather than returning to native CPU dispatch at each
uneventful halfline. Between those events it advances beam position and line
time in bulk. Actual event handlers, their ordering, native scanout, original
guest clocks and audio/GPU deadlines remain in use.

Two concrete dependencies prevent simply deleting the halfline deadline:

- The video hook also reasserts VI/SI/DI interrupt levels into the aggregate PI
  cause. Pending levels retain the original halfline deadline and handler.
- The optional native video-read helper assumes less than a halfline of lag.
  This prototype uses full video observation when that separate option is
  selected. The frozen504 control has the option off. Wider lazy reads require
  their own qualification; stale beam values are not an accepted shortcut.

The existing per-halfline implementation remains the functioning build-time
floor. The candidate is isolated private source/build selection, not a runtime
toggle. It uses portable C and no optional host instructions. Compilation on
another target and representative provider combinations are still unverified.

## Exact prepared jobs

H/s01-prepare600.py produces private machine/VI copies and a bounded48-case
floor/native event, deadline, state and beam fixture. Its preparation receipt
records source and output identities. No guest source or user save is modified.
Earlier599 is a superseded scheduling-only preparation, not a failed runtime.

- H/s01-build601-job.json: four normal-recipe compile/archive/link actions for
  the private host, with unchanged CPU, GPU, DSP/audio and libraries retained
  as attested inputs. Budget: build class,1CPU,0GPU,2GiB RAM,1GiB workspace.
- H/s01-contract602-job.json: compile/run the bounded fixture; no throughput
  claim. Budget: build class,1CPU,0GPU,1GiB RAM,0.1GiB workspace.
- H/s01-ab604-job.json: prepared rendered25-second ABBA with the same CPU in
  both arms, actual reset/IPL/apploader/card-load/Outset route, audio emulation
  enabled and muted output. Budget: timing class,1.5CPU,20%GPU,3GiB RAM,
  1GiB workspace. The prepared CPU is accepted504; if G01 adoption changes the
  selected CPU, freeze a fresh job using that same CPU in both arms.

Run measurements only at this item's serial gate and through the benchmark
pool. Establish a built performance benefit before expanding correctness
qualification. Then exercise MMIO/input/IRQ acknowledgements, reset/retiming,
actual gameplay, affected provider substitutions and portability. Keep original
saves, guest simulation counters, audio delivery and host-load evidence. Neither
reduced turn counts nor passing synthetic fixtures establish a gameplay gain.

Tracking: `beads-dvy.1.7`, related to campaign `beads-2wy8.1`. No NEXT_ITEM or
default promotion is implied by this preparation.

## Wider private-owner package and normal workflow preparation

Private617 combines the video replacement with aligned private audio/GPU pump
boundaries on the existing16,384-cycle CPU grid. Actual PCM/DMA/AI/ARAM/AID
events still constrain execution. Audio advance still executes every original
12,600-cycle DSP batch; rendering, CPU cap and guest clocks are unchanged.
The AOT DSP floor retains its conservative audio deadline and software graphics
retains its original GPU deadline. Private pump delivery may move by up to one
existing CPU quantum, about33.7 microseconds at486MHz. This is an unqualified
HLE timing hypothesis, not established interrupt/order/audio compatibility.

- Built video-only601: executable SHA256
  `05bb3c055f65047a153a278c0a520edc1819bd2793cbf9efbdda42dc7ca12de9`.
  Four normal-recipe compile/archive/link actions, unchanged control CPU and
  runtime libraries. No gameplay result is claimed.
- Wider619: six normal-recipe actions for machine, VI and audio objects,
  two archives and the host executable. The combined622 build/component request
  was denied by another timing lease; no job launched. The single626 retry
  subsequently received a lease and completed all six build actions and the
  48-case component fixture. Host SHA256 is
  `6f8ea909d7ce28519baa13736bfd0b8a5c0019720ed65b93c1a2146320a2169f`.
- Prepared624: a distinct rendered25-second ABBA for wider619 versus504,
  using the same504 CPU in both arms, muted output and enabled audio emulation.
  It checks actual provider reports and retains raw endpoints/host load. It
  does not relabel video-only604. Its source/binary/card preflight passes; the
  serial measurement is now released after the documented G01 pivot. This is
  not adoption, endurance, save/reload or broad provider qualification.
- Private630: unapplied framework/title patches for normal producers, CMake,
  public VI/audio declarations, CLI forwarding and receipt identity. The separate
  `--service-events halfline|observable` selection keeps existing service-stack,
  native memory publication and graphics optimizations. Default stays `halfline`;
  `observable` requires independent device owners. Python AST and patch-application
  checks pass; selecting the machine source projects exactly to original or617.
  This is prepared source, not a compiled normal-workflow result. Superseded
  preparation627-629 is not a qualified implementation.

The Deck component-build attempt could not start a compiler: the compatible
environment has no installed C compiler. Its tiny staged source fixture was
removed after retaining the local input/archive and environment evidence. This
is missing portability evidence, not a product failure. SERVER has neither the
current build nor a verified compiler/backend; do not present it as a ready
matched timing target. Existing floor/provider and real-game gates remain open.

## Completed rendered comparison624: no useful gain

One granted local timing lease runs A-B-B-A with the same accepted504 CPU,
real reset/IPL/apploader/card-load/Outset route,25-second rendered unpaced
intervals, audio emulation enabled/muted, guest endpoints and external1Hz load.
Only the host's video/private audio/GPU service boundaries change.

| Arm | Game updates/sec | Process CPU ms/update | Host CPU busy | Underrun requests |
| --- | ---: | ---: | ---: | ---: |
| A1, control504 | 25.6359 | 39.7156 | 30.80% | 636 |
| B1, wider619 | 24.7218 | 41.6750 | 29.10% | 768 |
| B2, wider619 | 29.1987 | 34.5361 | 19.44% | 150 |
| A2, control504 | 29.0392 | 35.0443 | 15.62% | 160 |

Means are27.3375 versus26.9602 updates/sec, about-1.38% throughput and+1.94%
CPU cost. Paired throughput is-3.57%/+0.55%; paired CPU cost is+4.93%/-1.45%.
These mixed/load-sensitive results establish **no useful gain**, rather than a
reproducible universal regression or win. Do not promote this package. Native
dispatches fall from about4,815/update to2,249-2,257/update, about53%, without
an accompanying built runtime benefit. DSP work remains about1,823-1,828 native
updates per game update (about1,829 in the final control). Reduced dispatch counts did not identify the dominant
remaining cost.

All four routes complete with zero CPU/DSP interpreter execution, native misses
or unsupported operations, original/copy card hashes preserved, positive
execution and correct actual provider identities. Timed resident and texture
materializations are zero; texture hits remain about4/update. Original clocks,
about16.19-16.22million guest cycles/update and1,066-1,068 PCM frames/update
are retained. This is card-load evidence, not native save/reload qualification.

A1/B1 raw framebuffers match byte-for-byte at fields3322,3922 and4000; the
4000-field pair was also visually inspected and shows Link, Outset terrain,
water and HUD. This is bounded route evidence, not exhaustive equivalence.
Audio underruns remain; B2 additionally reports216 dropped PCM frames, so
neither that arm nor the package establishes clean delivery/headroom.

Evidence: H/s01-624-benchmark/{results.json,analysis635.json}, H/s01-ab624-pool.json,
H/s01-frame-evidence637.json and actual BASE/sessions/s01-624-* logs, frame CSVs,
PPMs and native counters. Analysis635 keeps CPU/audio failure keys separate;
the earlier634 analysis was not an acceptance gate. No default, pin, PR or merge.
The next task uses the existing exact native RIPs to inspect generated CPU
work; do not repeat quantum tuning or expand this rejected package's matrix.
