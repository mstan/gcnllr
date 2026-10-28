# Native BIOS pipeline

Default renderer: direct Aurora native command, geometry/resource batching and
shader pipeline. The old packet/state-preparation path is an explicit comparison
build. `recompcore_build.py` resolves `--render-pipeline auto` to the direct
provider; native Aurora processing owns memory observations on the machine
thread. The GPU render worker remains. Shared copy/presentation kernels remain.

Owner handoffs use `tools/playtest_native_bios.py --work-root <work>
--host-receipt <native-build.json> --module-receipt <built.json> --ipl <ipl.bin>
--card-fixture <source.raw> --session <new-name>`. It verifies binary identities,
copies the card, boots actual IPL, opens Card, releases injected input and leaves
a normal window with real audio running. Local observations remain pending until
the owner replies. No cross-version snapshot is used.

`tools/bios_module_build.py` builds the BIOS CPU through the normal CMake
workflow. It takes the verified original complete firmware generation and
produces a BIOS-only AOT module. No Wind Waker chunks, title data, initial RAM
image, donor executable or title startup routine is included. The machine
owner still starts actual reset, executes BS1, checks the real DMA result and
continues through IPL and its menus.

The CPU and physical24-MiB MEM1 live in that module. Firmware uses the pinned
BlueWake fixed-storage, inline floating-point and gather pipeline, with native
operation helpers from pinned RecompCore. These statically called helpers do
not require an opcode decoder. Every accepted route must separately establish
zero interpreter execution and native misses. A source build alone is not that
proof. Firmware dispatch excludes the captured apploader arena; an actual
retail apploader takes precedence in the machine owner.

The module API includes native owner-boundary callbacks, matching CPU ABI and
IPL identity, physical memory bounds and execution/handoff counters. A BIOS-only
descriptor has no title ranges. The loader accepts that only for a matching
BIOS-only load; ordinary title loads retain their code/identity requirements.
Title packages can instead use `tools/firmware_module_build.py` to combine the
same firmware pipeline with the normal anchored DOL/REL producer in one CPU
and MEM1. That cold title path remains unqualified.

Build choices remain independent:

| Choice | Native/reference path | Accelerated path |
| --- | --- | --- |
| Firmware CPU | `--firmware-cpu reference`: original static bodies | `module`: shared fixed CPU/MEM1 native module |
| BIOS callers | `--firmware-services original`: actual native firmware routines | `sdk`: checked font/GX/math caller group |
| Graphics/copy services | software GX floor; eager memory publication | Aurora; observed resident/streamed copies and independent device domains |

The BIOS SDK group checks live code, inputs and available deadline budget before
replacing a native call. Sized RAM observations, pre-write invalidation,
reservation effects, FIFO order, terminal errors and native cycle charges are
preserved. Rejection executes the original native routine. This contract does
not require identical volatile scratch registers inside a replaced function.
GPU-owned results require guarded CPU/DMA observations; an eager CPU module
cannot simply be combined with deferred GPU memory ownership.

Example source build, with private verified inputs and output directories:

```powershell
python -B tools/bios_module_build.py --work-root <work> --firmware-native <original-generated> --out <new-private-output> --build-directory <new-private-build> --jobs 1
```

Optional CPU call adoption: add `--native-calls --blocks behaviour` to the
BIOS module build. It uses pinned BlueWake native cross-chunk calls with actual
firmware ranges, existing HLE caller hooks and the real owner boundary predicate.
Without the flag, the original native dispatcher remains. Treat the derived
CPU as an experimental build until actual boot and built performance pass.

The CPU already executes static native low-level semantics; SDK/font/layout/GX
operations are separately accelerated HLE. Neither implementation's private
state representation or aggregate boundaries constrain replacements. Original
native instructions remain the CPU/firmware floor; software GX is the graphics
floor. Current mixed-build qualification is tracked separately from the owner's
accepted fast BIOS visuals/audio.

Experimental whole sampler operation: select `--firmware-sampler native` with
`--firmware-services native-gx` in the title producer. The lower-level machine
producer also accepts `native-gx-inline`. The fixed choice is recorded in
receipts. `reference` remains the
default and retains original native replay/AOT. Captured-input oracle486 passes
55 sampler variants; real Card484 matches actual images but establishes no
speedup. See [the measurements](BIOS-LOAD-RESULTS.md). Keep broader operation
replacement work driven by measured remaining cost.

Build the machine with `tools/recompcore_build.py --firmware-cpu module` and
the desired caller/device providers. `tools/check_native_bios.py` takes both
`--host-receipt` and `--module-receipt`; it verifies binary identities, copies
the card fixture and runs hidden/muted controller checkpoints. Its optional
paced interval measures guest VI/clock/PCM cadence and audio starvation rather
than host presents. Audible quality still needs an owner check.

## Current qualification, 2026-10-26

Sliced-ownership follow-up, 2026-10-27: `--gx-copies composed --copy-owner sliced`
preserves untouched GPU intervals rather than downloading partial predecessors.
`--copy-owner whole` substitutes the whole-copy reference while preserving
native composition and the other optimized services. `auto` resolves at build
time and receipts record the actual provider. Memory and VI consumers enforce
the visible-interval contract; bounded overflow uses whole-copy materialization.
Hardware/machine checks and real reset pass, with zero timed materializations.
[Measurements](BIOS-LOAD-RESULTS.md) remain load-sensitive and normal audio is
not qualified. These results do not qualify a game or a product default.

Follow-up,2026-10-27: composed copies now download on memory-owner demand and
use independent GPU completion events. Ordinary FIFO/device quanta do not
force completion waits; earned PE notifications, explicit drains, observations
and bounded-copy backpressure retain ordering. Actual hardware/owner checks
pass. [Measured results](BIOS-LOAD-RESULTS.md) distinguish reduced transfers and
barriers from the small, load-sensitive runtime changes. The notes below retain
the earlier implementation's history; no full-speed acceptance is implied.

Latest, 2026-10-27: `--gx-copies composed` selects the complete experimental
owner-thread group: asynchronous readback, retained GPU ownership after ordered
completion, guarded RAM observers, and mixed native VI composition. It is
available in both `recompcore_build.py` and `native_title.py`; observing memory
and Aurora are required. Existing eager/streamed/software choices remain.
Normal BIOS route344 and an actual GPU/owner/PE comparison pass, including a
post-completion read of deferred bytes. The22 title-workflow checks pass.
No Wind Waker build or performance qualification of this group has occurred.

The earlier synchronous resident/composition candidate did not establish a
gain:339/340 measured38.62/37.89 VI Hz, but candidate load reached83.6% and
invalidated the comparison. Its two remaining materializations used the legacy
synchronous reader. The complete composed group retains the existing pooled
asynchronous pipeline for those reads; its ordered completion does not force
all guest RAM bytes to be stored before PE. Actual reads still require exact
bytes. Matching-RAM texture hashes are not published ahead of those stores.
Throughput/audio for the revised group remains unmeasured. The owner deferred
runtime/load testing on2026-10-27; its queued resource gate was cancelled before
any attempts. The [prepared A/B matrix](OPTIMIZATION-MATRIX.md) records the next
comparisons without launching or scheduling them.

Software graphics, original BIOS/SDK routines, coupled services and eager RAM
rebuild and complete real reset/Card route338 with zero CPU/DSP interpreter
execution/native misses and an unchanged source card. The actual Card image
was inspected. This is a functioning opt-out, not a speed claim. The native
routes match four captured checkpoints exactly; field612 differs in1856 pixels
inside the rotating-cube animation. Owner visual/audio acceptance remains open.
Campaign `beads-2wy8.1` links this framework work through `beads-dvy.1.1`.
Private machine-readable data is in diagnostics/services343-native-composed/
campaign-results.json. BIOS results are kept separate from untested games.

2026-10-27 native-service follow-up: the cooperative CP provider now observes
its owner-maintained ring/register state without waiting for raster completion.
The blocking build remains selectable. Four short BIOS/Card comparisons favor
the new path, but competing load differs substantially; no precise speedup is
qualified. The first comparison is45.9 versus41.0 VI Hz and19.0 versus22.0 CPU
ms/field. The reverse pair has a72.9%-busy control and is load-confounded.

Graphics ABI10 adds an opt-in native VI composition interface. It reads
immutable GPU display-copy generations directly, including cropped rows and
multiple bands. Mixed frames snapshot only CPU-owned spans and compose those
with GPU spans. CPU/DMA/debug reads still obtain the real bytes through the
existing memory observations. Unsupported layouts retain materialized MEM1
scanout; the software/eager provider has no composition implementation.

Select the group with `--gx-copies resident --gx-sync cooperative
--gx-worker synchronous --service-stack independent`, using an observing CPU
module. This also selects logical copy/PE publication with demand readback;
the streamed group retains physical readback retirement. GPU queue order and
immutable generation lifetime protect native scanout. This is build selection,
not a live provider switch or a change to guest clocks.

Actual GPU copy/filter tests pass, including reversed generations, mixed
CPU/GPU rows, exact RGBA comparison against uploaded reference bytes and
malformed-plan rejection. Native RAM-overwrite/stride/crop contracts and21
title-workflow checks pass. The real reset/Card route337 has zero CPU/DSP
interpreter execution/misses,1081 native scanouts and unchanged source card.
Root and Card captures match the earlier build exactly. Two materializations
per displayed field remain; throughput, steady audio and owner acceptance of
this group are pending. Evidence is in private diagnostics/services329-native-
boundary, services330-native-cp, services335-native-vi and sessions329--337.

The normal BIOS-only module and eager/streamed hosts build. Main-checkout
firmware contracts and21 title-workflow checks pass. Physical-memory tests
exercise the production per-source compiler options against actual native
memory helpers. The full host build exposed and fixed deferred CMake SDK
inclusion, which the earlier component build did not exercise.

Earlier private candidates reached the real BIOS/Card route with clean native
counters and inspected captures: the SDK group measured about38 VI Hz, a
partial fixed CPU44 Hz, and complete fixed CPU47.7 Hz. These short,
load-sensitive checks still fail normal cadence/audio. Prepared hot blocks
measured44.1 Hz and established no gain; that experiment is not selected. Its
older pointer-based build305 was retired, unmeasured, after this reassessment.

Normal-build execution, steady audio, default promotion, mixed-provider
qualification and owner acceptance remain open. The next check compares eager
and streamed services on the BIOS-only CPU under recorded machine load. No new
Wind Waker performance claim follows from this BIOS work.

Private evidence is under `G:/Temp/Codex/gcnllr`: normal CPU receipt
`recompcore-system/bios-native-v1/built.json`, host receipts
`recompcore-system/bios-native-{eager,streamed}-host/native-build.json`, source
integration records in `diagnostics/services325-source-integration`, and build/
resource/comparison records in `diagnostics/services326-normal-bios`.
