# Native optimization burndown and prepared A/B tests

Owner resumed implementation/runtime work under the focused burndown goal. Use
[the boundary-aware subsystem burndown](SUBSYSTEM-OPTIMIZATION-BURNDOWN.md)
for current priorities and the full opportunity inventory, with BIOS first.
This document and its 37-case JSON catalog retain prepared test recipes and
historical experiment entries. They do not constrain replacements to current
APIs, certify that every candidate is runnable, or authorize a new test batch.

Owner issue: `beads-dvy.1.1`. Central optimization campaign: `beads-2wy8.1`.
Audit: 2026-10-27. Source of truth for cases, test commands, scenarios and
dispositions: [optimization-cases.json](../profiles/optimization-cases.json).
Historical measurements remain in [PERFORMANCE-BURNDOWN.md](PERFORMANCE-BURNDOWN.md).

The owner resumed BIOS runtime/load testing after preparation, then requested
immediate measurement without a CPU-load cutoff. The matched-source N15 batch
has completed; [results and remaining work](BIOS-LOAD-RESULTS.md) show no
demonstrated gain and failed paced audio. Its old retry controller is stopped.
Preparing this matrix does not promote a default, advance title pins, qualify
audio, or establish a new performance gain. BIOS is the active workload; all
gameplay work remains parked.

## What this inventory covers

The audit follows the actual path: static CPU and native callers, memory and
code identity, device deadlines/MMIO, FIFO translation, draw preparation,
textures and copies, VI presentation, DSP/PCM delivery, media/persistence,
and production host costs. It includes substantial donor replacement as an
alternative to preserving expensive internals. Existing pinned donor findings
in [DONOR-COMPARISON.md](DONOR-COMPARISON.md) are reused; these are not new
upstream benchmarks or claims about other games.

This is a finite, comprehensive inventory of the current architecture and
known alternatives. It cannot guarantee that no future profile will reveal
another opportunity. Every entry has evidence, a specific A/B boundary,
caller-contract scenarios, existing test anchors, missing work, workloads and
metrics. **A specification for missing code is not a runnable candidate.**

The CPU and the DSP floor already execute static native code. The remaining
opportunities include replacing larger instruction streams or repetitive
host work with native services, then avoiding redundant checks, preparation,
handoffs and transfers. HLE and native execution are separate properties.

## Ordered burndown

`Recipe` means supported build selections and BIOS commands can be prepared;
it does not mean new matched binaries exist or their runtime tests passed.
`Implement` means the candidate still needs code and its differential fixture.
`Parked` requires title work. `Reassess` preserves an unsuccessful experiment
until new evidence changes its case.

| ID | Area and A/B comparison | Disposition | Priority |
|---|---|---|---|
| N01 | Current integration vs a complete donor execution/service pipeline | Implement | 1 |
| N02 | Reference static CPU vs fixed CPU/MEM1, inline FP and gather module | Recipe | 1 |
| N03 | Original native BIOS routines vs native font/GX/math callers | Recipe | 1 |
| N04 | Per-call code checks vs generation-qualified native bindings | Implement | 2 |
| N05 | Original blocks vs prepared/broader static native blocks | Reassess; no gain established | 3 |
| N06 | Checked REL dispatch vs observed live-code/direct continuations | Parked | 2 |
| N07 | Current compiler profile vs identified LTO/PGO/ISA package | Implement | 3 |
| N08 | Scalar memory guards vs native caller spans/bulk operations | Implement | 1 |
| N09 | Guarded vs eager native CPU with identical eager copies | Parked | 2 |
| N10 | Texture content hashing vs published memory generations | Recipe | 2 |
| N11 | Coupled device service vs independent cached deadlines | Recipe | 1 |
| N12 | Native polling/context routines vs idle/context service | Implement | 2 |
| N13 | Threaded FIFO translation vs owner-thread translation | Recipe | 1 |
| N14 | Full barriers vs cooperative CP/PE/VI observations | Recipe; a group, not isolated CP | 1 |
| N15 | Streamed materialization vs retained generations/native mixed VI | Maps/barriers reduced; runtime changes small/provisional | 1 |
| N16 | Eager copies vs resident copy/texture ownership | Recipe | 2 |
| N17 | Current texture conversion vs additional native/GPU format views | Implement | 2 |
| N18 | Per-draw preparation vs immutable shader/state/uniform plans | Implement | 1 |
| N19 | Current vertex/index decode vs prepared format/topology jobs | Implement | 2 |
| N20 | Current FIFO path vs larger gather/ring/packet batches | Implement | 2 |
| N21 | Current cold/warm cache path vs identified cache/preparation policy | Fixture missing | 3 |
| N22 | Software LLE graphics vs Aurora, other optimizations retained | Recipe; substitution gate | 1 |
| N23 | Static-native DSP floor vs native DSP HLE | Recipe; private catalog required | 1 |
| N24 | Current DSP blocks/protocol vs larger native mixer/protocol service | Implement | 2 |
| N25 | Current PCM delivery vs measured native transport/event batching | Implement | 1 |
| N26 | Current DI/media loading vs native read/decode service | Parked | 2 |
| N27 | Register/byte EXI/SI/RTC/card work vs native transactions | Implement | 3 |
| N28 | Production bookkeeping/allocations/locks vs prepared publication | Implement | 2 |
| N29 | Coherent optimized package vs maintained native control | Recipe; package comparison | 1 |
| N30 | Original title bodies vs optional measured title-only kernel | Parked | 3 |
| N31 | Segmented copies/publication joins vs immutable in-packet encoding | Recipe; loaded favorable samples | 1 |
| N32 | Checked native firmware/batched VI vs observed spans/queued VI | Recipe; combined bundle | 1 |

N15 has now been measured on Card and Options without a demonstrated gain;
do not repeat it unchanged. The coherent N29 package remains unmeasured.
Evaluate a materially different lazy-readback/completion boundary or the
larger N01/N08/N18 replacements using current attribution. Run compatible
changes as a labelled package; subdivide to explain a result or regression. Reuse
N02/N03/N11/N13/N14/N16 recipes as those isolations. Do not launch every matrix
row just because a command exists.

For new implementation, first assess N01, N08 and N18 against the resulting
profile. They can eliminate whole categories of work. Audio N25 is a separate
acceptance problem: observed guest underproduction cannot be repaired by
enlarging a queue. N05 stays deferred after unsuccessful experiments. No game
specific PC, object layout or frame-rate assumption enters shared providers.

## Preparing the tests without running them

From the framework root:

```powershell
python -B tools/optimization_matrix.py validate
python -B tools/optimization_matrix.py prepare --out G:/Temp/Codex/gcnllr/ab-plan-new
```

This creates three small files: `plan.json`, `bindings.example.json` and a
runbook. It does not build, launch, schedule, touch media, copy saves or measure
machine load. There is intentionally no automatic runtime executor.
The JSON catalog currently contains 37 cases. Generated recipe/job counts
depend on the selected cases and available implementations; they are inventory,
not progress or a required test campaign. Unimplemented entries have contract-test commands and explicit
new-test scenarios, but no invented runtime candidates.

To resolve a specific experiment, fill a private copy of the bindings example
with input paths and frozen A/B host/module receipts, then prepare a new output:

```powershell
python -B tools/optimization_matrix.py prepare --case N15 --bindings G:/path/local-bindings.json --out G:/path/resolved-plan-new
```

Commands are argv arrays with repository-root cwd, never shell strings. Braced
fields are unresolved prerequisites. Each side carries its complete effective
provider configuration and the actual changed settings. Binding checks receipt
configuration and retains its metadata/hash; the runtime checker subsequently
verifies the executable, DLL closure, firmware and CPU-module hashes. A bound
receipt is not an executed or accepted test.

Use the supported original firmware generation and private DSP preparation.
The module prerequisite is `tools/bios_module_build.py` with `--work-root`,
`--firmware-native`, `--out`, `--build-directory` and `--jobs 1`; reference CPU
variants must not load that overriding module. Longer generation/build time is
acceptable. Host build recipes reuse a configured work root serially, then call
`freeze_native.py` **before** another configuration can overwrite its output.
Do not execute all build recipes in parallel against the shared CMake tree.

Contract commands identify their A/B provider. Supply separately configured
`BUILD_TESTING=ON` trees where compile-time test behavior differs; an empty CTest
selection is an error. Actual GPU and software fixtures use the corresponding
frozen libraries, and streamed fixtures apply only to capable providers.
Create each new contract output directory before executing its commands;
preparation deliberately does not create paths in external build/test trees.
Source files listed in a suite are coverage anchors, not a promise that every
file is already attached to normal CMake. The legacy TEV mutation script's
ABI7/8 limitation is recorded as a fixture gap, not counted as ABI10 coverage.

## Qualification checklist for each useful package

| Gate | Prepared check and required evidence |
|---|---|
| Q1 Identity and comparability | Freeze actual sources/build receipts, native modules and full DLL closure. Record compiler/options, CPU/GPU/driver/OS, render size/backend, feature/audio settings, card/IPL identities and explicit package label. Different optimization packages are separate results. |
| Q2 Caller contract | Run the listed existing component fixtures plus each missing-case scenario after implementation. Check return results, required RAM effects, alias/reservation/invalidation, IRQs, ordering, terminal errors and required timing. Do not require equal volatile scratch state or internal instruction traces. |
| Q3 Real boot and controls | `check_native_bios.py` starts reset with the actual IPL; fixed guest-field stick/A input selects Card or Options. Retain actual framebuffer captures, advancing cycles/draws/fields/PCM and zero native misses/CPU-DSP interpreter counters. Inspect differences; a correct counter alone is insufficient. |
| Q4 Matched throughput | After reset/menu warm-up through field1100, `--benchmark-fields 360` measures equal rendered unpaced guest fields with audio emulated. Two discarded route warmups, A/A controls, then ABBA and BAAB. Retain each raw sample and load history; report guest clock/VI independently from host presents. BIOS fields are not game updates. |
| Q5 Paced delivery | Separate `--live-seconds 10 --live-warmup-seconds 2` intervals at normal speed. Startup/refill separate; retain PCM/guest-second, underruns, missing bytes, drops and frame-time CSV. Dummy output keeps unattended tests muted but does not establish audible quality or long endurance. |
| Q6 HLE/LLE and mixed builds | N03 original native callers, N11 coupled services, N22 software graphics and N23 AOT DSP replace their groups while retaining other optimizations. Repeat a combined floor plus representative mixes. Eager CPU must reject deferred GPU memory; software GX is eager. A slower floor is acceptable. |
| Q7 Persistence/lifecycle/endurance | Later use disposable cards for real save/fresh-process reload; preserve source SHA. Repeat reset, memory-card enter/exit, pause/resume and provider shutdown/error; retain RSS/GPU resource/handle trends over an extended run. Current-build snapshot support is a separate capability; no cross-build save-state compatibility. |
| Q8 Game/generalization/host gate | Parked: fixed Outset movement/camera, real area/REL transitions, 10-minute gameplay, native save/reload, rendered audio-enabled 1.30x headroom, another title/variant where fixtures exist, and portable fallback qualification for host-specific work. BIOS/donor source checks do not pass this gate. |

Fixed-work sampling still queries the debug interface; its observation and
checkpoint/poll overhead is part of both samples. Inspect the A/A variation
and N28 before treating a small difference as a gain. Menu animations/RTC may
produce small capture differences; retain and review them instead of silently
masking pixels. Guest work/cycle/draw/PCM differences need an explanation.
Per-run caches are isolated: route warmups do not establish persistent shader
cache warmth. N21 must explicitly prepare a separate cold/warm experiment.

The headless checks preserve actual audio emulation and write buffered
`frame-times.csv`. They do not claim a physical presentation interval or audible
quality. Normal-window, normal-audio owner validation comes after technical
checks and is not launched during this preparation task.

## Results and decision rules

Keep plan, bindings, raw `result.json`, host log, frame-time CSV, actual captures,
DSP journal and source-card before/after identities together. Retain individual
A/B/AA values, not just averages. Calculate CPU-time savings separately from
throughput change. Distinguish firmware, contract-only and per-game rows in
campaign data; Wind Waker and other titles remain untested for this package.
Prepared offline `compare_native_bios.py` commands compare each AA/AB pair,
verify captured bytes and native counters, report actual pixel differences and
separate CPU savings from throughput change. They withhold performance figures
for failed/deferred/incomplete pairs and never automatically qualify a gain.

An introduced functional defect fails that candidate regardless of speed.
Identical original/candidate failures are shared defects, tracked separately.
Within measurement variation, mixed results are neutral/inconclusive.
Adopt only neutral or positive performance **per game**; one game's gain never
offsets another's reproducible regression. LLE opt-outs need functional proof,
not equivalent speed. Source/binary identities and fixture availability must
be rechecked when work resumes.

Before any later runtime testing, check host/drive headroom and coordinate the
central `G:/Temp/Codex/.benchmark.lock` slot with other engine sessions; the
preparation tool does not acquire, replace or remove another session's lock.
Defer invalid loads without classifying them as a performance failure. The
preparation-stage retries were cancelled. The owner-requested immediate BIOS
batch is complete and its previous30-minute retry controller is stopped.
