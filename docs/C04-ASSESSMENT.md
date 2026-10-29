# C04 admission assessment — deferred

2026-10-29: independent validator disposition **NO_USEFUL_GAIN / UNPROMOTED**.
The standalone SDK/REL admission package is deferred in `beads-vkf3`, related
to optimization campaign `beads-2wy8.1`. No PR or default change is warranted.

Experiment `62b072ef66113f36147471d6c80b2ad60415c87f` remains on local branch
`perf/c04-native-admission`. The active runtime/build/test source is restored
byte-for-byte to `f07bfb9515082a964c36a4bbafb095dbb2d584b7`. Accepted binaries
and title `8aee768e36ee8e12e7f0bab613267cb61b3e056a` (framework pin `f07bfb9`)
are unchanged. No owner session was moved or stopped for this restoration.

The candidate shared an existing revocable main-code permission inside the
native CPU module for SDK admission and REL/main continuations. Its focused
compiled contract passes. Actual reset/IPL, apploader, DOL, live REL, copied-card
load and Outset movement pass with the checked-host replacement too. The
exercised routes report zero CPU/DSP interpreter execution, native misses and
unsupported operations. This is bounded evidence, not exhaustive correctness.

Matched rendered, unpaced Wind Waker GZLE01 ABBA518 used one local Windows
capacity reservation, identical scene/settings and audio emulation with muted
output. Each measurement lasted about25 seconds. Game updates are read from
actual guest state separately from VI/presentation.

| Run | Package | Game updates/sec | Process CPU ms/update | Host CPU busy | Audio underrun requests |
| --- | --- | ---: | ---: | ---: | ---: |
| A1 | Baseline | 27.1782 | 38.1367 | 38.90% | 466 |
| B1 | C04 | 24.3541 | 42.4215 | 50.92% | 772 |
| B2 | C04 | 20.4860 | 49.7186 | 58.95% | 1058 |
| A2 | Baseline | 21.8312 | 47.0436 | 56.32% | 983 |

Means are24.5047 baseline versus22.4200 candidate updates/sec (raw−8.51%),
and42.5902 versus46.0701 CPU ms/update (raw+8.17%). Host load changed materially;
baseline A1/A2 alone varies substantially. These samples establish neither a
causal regression nor a useful gain. No further scalar admission tuning or
benchmark matrix is justified. Normal30Hz,1.30x headroom and steady clean audio
remain unmet. Guest cycles and PCM production per update remain comparable;
there is no audio stretching, dropped simulation or guest-clock change.

Evidence is retained privately, outside delivery folders. Let
`H=G:/Temp/Codex/gcnllr/diagnostics/services356-critical-path` and
`W=G:/Temp/Codex/gcnllr-ww504`:

- `H/c04-review520.json`: machine-readable per-game samples, frame-time tails,
  provider logs, execution observations and image hashes.
- `H/c04-513/inputs.json`: exact compiler/link recipes and1112 frozen/rechecked
  dependency leaves. Candidate binaries/receipts remain in `H/c04-513`.
- `H/c04-517`: GCC C11 optimized, warnings-as-errors compiled contract result.
- `H/c04-516`: checked-host build/receipt; `W/sessions/c04-519-checked` contains
  actual checked-provider boot/gameplay observations and zero-miss counters.
- `H/c04-ab518-pool.json`, `H/c04-518/results.json` and
  `W/sessions/c04-518-{A1,B1,B2,A2}`: raw host telemetry, built identities,
  individual results, frame-time CSVs, logs and actual framebuffer captures.
  B1/A2 fixed-field images match; ordinary baseline timing variation remains.

Original native memory-card data is unchanged. Retain the experiment and raw
evidence for the ongoing campaign; they are not owner-delivery builds. The
earlier interrupted515 attempt is excluded from this completed comparison.
Move to the next larger measured operation only after the validator's explicit
serial handoff. Further BIOS-only qualification remains deferred.
