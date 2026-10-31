# G05: GPU-resident high-resolution presentation

Owner directive, 2026-10-30:
`C:/Users/Matthew/Desktop/GPU-HIGH-RESOLUTION-RENDERING-GUIDE.md`.
This is an outstanding package in the
[subsystem burndown](SUBSYSTEM-OPTIMIZATION-BURNDOWN.md), not an implemented
feature or a new parallel implementation task. BIOS remains the accepted
foundation; Wind Waker is the first demanding gameplay validation target.

## Targets

- Required: 16x internal resolution at normal guest speed with measured
  execution headroom on the owner's PC. Retain the existing 1.30x headroom
  gate and measure actual game simulation separately from presentation.
- Desired: 32x and 64x at full speed with headroom, subject to bounded resource
  admission. Later: qualify 16x on compatible lower-end pool targets.
- Internal raster density and host window size are separate settings. Do not
  claim a scale is achieved by stretching a lower-resolution image.
- Set improvement targets from this runtime's measured baseline. The guide's
  unverified historical GPU-reduction percentage is not evidence or a target.

## One coherent native/GPU operation

Publish compact immutable draw/primitive jobs at the natural graphics boundary.
Reference resident geometry, textures, palettes and required blend/depth/state
through explicit lifetimes and writer generations. Upload jobs and changed
source ranges, rather than a CPU-rendered enhanced framebuffer. CPU preparation
and upload work must not grow with internal scale.

Use one preparation for native and enhanced consumers. Native console-visible
EFB/copy results retain their exact contract; enhanced rasterization is local
presentation work. Avoid CPU pixel loops proportional to scale, a second CPU
render pass, full enhanced-frame uploads, and host shadow arenas sized by S^2.
Prune hidden/off-screen work and preserve compatible draw fusion. Bound render
targets, scratch storage and cache lifetimes by actual jobs/tiles and device
limits. Admit high scales safely; any reduced presented size is explicit and
logged, never silently reported as successful requested-scale rendering.

Extend the existing first-class Aurora infrastructure and ecosystem-owned code.
Use hardware documentation and the guide's in-house gbarecomp references for
new design. Preserve the owner's existing approved donor architecture; do not
copy/translate new third-party renderer source or turn an independent black-box
accuracy oracle into the shipping renderer for this package.

## Caller contract and fallback

Scale must not alter console-visible framebuffers, guest memory, canonical
hashes or serialized simulation state. Preserve native-resolution CPU/GPU
readbacks and render-to-texture observations, including pause-screen copies.
Do not feed downsampled enhanced output into simulation as a substitute for
qualified native results. All guest writers, including CPU, DMA, reset,
current-build state restore and rollback, invalidate affected resident content
and enhanced history. Older save-state compatibility remains unnecessary.

Enhanced data, scale and window geometry stay out of canonical snapshots,
hashes and netplay identity by default. If GPU results feed simulation, retain
the exact native contract and qualify deterministic cross-vendor/backend
behavior and mixed-peer rollback before use; agree a common supported profile
once before frame 0, with the functioning software floor as fallback.

Keep a functioning portable CPU consumer under the same immutable-job contract
for unsupported GPU environments. Preserve build-time HLE/LLE substitutions
and representative mixed builds. No invented visual content is implied.

## Bounded implementation and qualification

First measure the existing path at 1x, 2x, 4x and its current supported maximum.
Record CPU cost, per-pass GPU timestamps, upload bytes, process/GPU memory and
actual guest cadence. Separate S-scale overhead from the native 1x cost.
Inspect the real resolution path before asserting that the guide's CPU-shadow
anti-pattern exists here; GPU-native drawing alone does not prove compliance.

After a coherent candidate exists, compare matched built workloads and settings
on one qualified host per pair, with recorded other load and raw samples. At
minimum retain before/after GPU timestamps at 1x, 4x and maximum scale. Require
scale-independent CPU preparation/uploads, bounded memory, actual 16x output,
normal gameplay speed and the existing headroom/audio/frame-pacing gates.
Compare native framebuffer, guest-memory and state hashes across scales and
against the pre-change build. Exercise native saves, current-build save/load,
rollback, reset and real window resize; validate graceful resource admission
and a built/running portable fallback on another compatible target. Preserve
actual framebuffer evidence without retaining unbounded HD captures.

Reuse G01-G04, M01-M03 and R01 work where relevant; this package does not close
those rows by association. Keep game-specific acceleration optional and in
title packages. Do not expand C02's bounded comparison into this scale matrix.

## Prepared implementation assessment, 2026-10-31

Source inspection only, while M02's full CPU build runs; no G05 candidate,
build, GPU measurement or acceptance is claimed. The first-class renderer
already submits native geometry to Aurora. `src/native_services/gx.cpp`
explicitly fixes its EFB scale to1.0. This is not evidence of a CPU enhanced
pixel renderer; do not invent that bottleneck here.

Simply raising that scale is insufficient. Our `gpu_bridge.cpp` display-copy
capture constructs native-sized bands and explicitly rejects a scaled capture
rectangle. Depth observation also sizes its native readback from the selected
framebuffer. Enhanced pixels cannot replace the exact native bytes consumed
by guest copies, peeks and textures.

The coherent candidate must share prepared immutable geometry/state/resource
jobs between an exact native consumer and an enhanced presentation consumer.
Keep native EFB/copy ownership and guest-visible results intact; retain enhanced
GPU bands separately through VI composition, without downloading or uploading
an enhanced CPU image. Both consumers share source preparation and resident
resource identities. Replaying CPU draw preparation for the second consumer
would violate the scale-independent work contract.

Prepare the first measurement around that complete path: native control versus
shared-job presentation at1x,2x,4x and the admitted target, with actual raster
dimensions, per-pass GPU timestamps, upload bytes and resident/scratch peaks.
Use native hashes and copy/readback observations to distinguish visual success
from canonical correctness. Requested/admitted dimensions and resource limits
must be explicit; a scale setter alone cannot qualify16x. M02 retains the
current serial runtime measurement gate; these are work-ahead findings only.

Tracking: central `beads-dvy.1.5` under `beads-dvy.1`, related to campaign
`beads-2wy8.1`, label `campaign:optimization-campaign`. The existing live server
and metadata moved to port30835; a process-local client override restored
tracking access without forcing a lock or terminating a shared process.
This is documentation/planning only; claim the issue before implementing G05.
