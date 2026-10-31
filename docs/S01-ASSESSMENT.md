# S01: observable-event scheduling

Status, 2026-10-31: isolated work-ahead preparation while G01 waits for test
capacity. **Not built, tested, measured or accepted.** G01 remains the current
serial qualification item. BIOS acceptance and production defaults are unchanged.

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
