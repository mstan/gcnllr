# Deferred qualification and optimization

Owner decision, 2026-10-28: **BIOS passes user validation. Move on to Wind
Waker.** The owner observed the first-class Aurora BIOS and accepted its
rendering, controls and audio. Do not reopen this milestone for a larger CPU
test campaign, another routine owner handoff or additional BIOS optimization.
Accepted evidence: private `sessions/bios-owner-aurora469/observations.json`
and `recompcore-system/bios-native-aurora466-host/native-build.json` beneath
`G:/Temp/Codex/gcnllr`. Keep that reproducible baseline.

The items below are deferred work, not failed user validation or prerequisites
for starting the game. Existing evidence stays valid within its recorded scope.

| Item | Deferred work | Revisit when |
| --- | --- | --- |
| BIOS endurance | Long-running menu/audio/resource-retention checks. No memory leak has been established. | A repeatable owner report, a game defect sharing the cause, or a later endurance milestone. |
| BIOS performance margin | Formal sustained frame-time/audio measurements and 1.30x unpaced execution headroom. | After playable Wind Waker passes owner validation, if further headroom is useful. |
| Expanded provider combinations | Broader BIOS HLE/LLE and mixed-build regression coverage. | A provider changes or a specific composition is needed. Preserve functioning build-time alternatives now; qualify affected contracts proportionately. |
| BIOS persistence stress | Additional Card-browser save/delete/reload stress on disposable fixtures. | A persistence defect or planned persistence qualification. Native saves remain protected; actual Wind Waker save/reload is part of game validation. |
| Window stress | Extended resize/maximize/restore coverage beyond the checked route. | A reported defect or an affected window/render change. Future handoffs must already respect the usable desktop area. |
| CPU edge cases | Broader low-level instruction/exception corner-case coverage. | A concrete failure or newly exercised behavior. |
| Native calls and sampler | Further tuning or promotion of CPU476 calls and sampler483. Existing measurements establish no additional speed win. | A new profile or substantial implementation selects a useful experiment. Keep these unproven options out of the default. |
| Further BIOS consolidation | Wider BIOS-only native execution, memory and draw-preparation replacements. | A demonstrated game bottleneck shares the work or the owner requests more BIOS optimization. |

This deferral changes work order. It does not remove the LLE/HLE architecture,
native execution accounting, save preservation or the need to fix actual
regressions. HLE may replace whole cooperating systems with different internals;
keep its functioning LLE alternatives and required observable caller contract.

## Next deliverable

Bring Wind Waker onto the accepted first-class Aurora infrastructure. The
direct-renderer texture-copy path now passes focused real-GPU502 checks;
actual title qualification is next. Reuse performant donor
operations and existing useful copy kernels without reinstating the old packet
renderer as the normal path.

Then boot actual reset/IPL, disc/apploader, DOL and guest-loaded RELs into the
title and controllable gameplay using the existing native save on a copy.
Prepare a normal-window, normal-audio owner playtest for movement, camera,
transitions and native save/reload. Keep automated checks short, targeted and
muted; do not precede the handoff with an exhaustive benchmark matrix. Address
observed defects and measured major costs, then expand performance qualification.

Tracking: framework `beads-dvy.1`, deferred BIOS follow-up `beads-dvy.1.3` /
[gcnllr#1](https://github.com/mstan/gcnllr/issues/1), Wind Waker `beads-oib.1`.
