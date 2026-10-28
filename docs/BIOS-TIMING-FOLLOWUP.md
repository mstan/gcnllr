# Deferred BIOS timing and audio issue

Tracking: [gcnllr#1](https://github.com/mstan/gcnllr/issues/1).

Current central follow-up: `beads-dvy.1.3`, deferred under the gcnllr epic and
related to optimization campaign `beads-2wy8.1`. On2026-10-27 the owner accepted
the latest BIOS handoff as good enough for now and redirected work to actual
games, starting with Wind Waker. Automated BIOS tests were stopped. This does
not establish pristine cadence/audio or indefinite resize correctness.
Current measured results, correction of startup-versus-Card attribution and
the latest native memory experiment are in [BIOS-LOAD-RESULTS.md](BIOS-LOAD-RESULTS.md)
and the updated GitHub issue. The older measurements below use a different
runtime composition and must not be presented as the latest candidate.

Owner decision, 2026-10-24: retain this defect for follow-up and proceed with
Wind Waker integration. The pristine BIOS gate is still open.

The best recent broader delivery run is `bios-matrix111`, with the optimized
graphics/firmware/clock providers, strict native CPU, static DSP AOT, D3D12,
actual WASAPI output muted, and a copy of a formatted 16 MiB memory card.
The host is a Ryzen 7 9800X3D with an RTX 3080 Ti.

| Screen | Duration | VI Hz | Main CPU ms/field | Underruns |
|---|---:|---:|---:|---:|
| Cube | 30.02 s | 59.969 | 10.16 | 0 |
| Options | 30.04 s | 59.958 | 12.58 | 0 |
| Sound | 30.05 s | 59.937 | 13.66 | 0 |
| Calendar | 30.03 s | 59.967 | 14.08 | 0 |
| Full card manager | 142.36 s | 59.864 | 13.95 | 18 |

The card interval had zero underruns through 122 seconds. The complete route,
including boot/navigation, has 27 presentation gaps over 25 ms and a maximum
33.804 ms gap. All four short menu intervals also contain occasional gaps.
Mean cadence therefore does not establish perfect pacing. Earlier builds
could underrun on Options or Sound within seconds; current short checks do
not establish indefinite operation there.

CPU and DSP journals are complete: zero interpreter instructions and unresolved
native misses; 3,273,842,519 native DSP instructions in run111. Private data is
retained at `G:/Temp/Codex/gcnllr/sessions/bios-matrix111`: `delivery.json`,
`delivery-run.json`, `frame-times.csv`, `run.log`, actual final framebuffer and
binary/service receipts. Reproduction uses the owner's firmware and a copied
formatted card, never an original progress file:

```powershell
py -3 tools/check_bios_delivery.py --work-root G:/Temp/Codex/gcnllr `
  --bios F:/path/to/bios --session bios-followup --dsp aot --port 45473 `
  --root-seconds 30 --seconds 600 --all-screens --defer-captures --fail-fast `
  --card-fixture F:/path/to/copied-formatted-card.raw
```

This is not a demonstrated memory leak. No sustained memory-growth measurement
has been collected. Frame/cycle observations show bursts of additional CPU
work and occasional GPU waits. Diagnostic112 found main/base priority 17 in
all 165 samples; MMCSS quota throttling was not established. Vulkan, low-power
GPU selection, O3 runtime compilation and generated-shard LTO did not pass the
delivery gate and were not adopted as defaults. No other process was changed.

Keep the optimized providers. Do not mask slow guest execution with host FPS,
frame interpolation, skipped rendering or a larger audio queue. Future work
should correlate memory/queue growth and workload costs with the failure,
then qualify sustained guest cadence, presentation tails and audio separately.
