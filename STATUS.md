# Implementation status

Tracked centrally as `beads-dvy.1.1`, under `beads-dvy.1` / GameCube `beads-dvy`.
This file distinguishes actual local evidence from intended capability.

Wind Waker integration now reaches the rendered title / PRESS START screen
through real reset/IPL/apploader/native DOL/REL, with zero CPU interpreter
instructions and native misses through field 2400. DSP remains LLE in this
bring-up route. Shared DSP/GPU fixes pass 56/56 ROM-free checks, actual GPU
contracts and an exact five-menu BIOS framebuffer/PCM regression. Gameplay,
game speed and saves remain unqualified. See [boot evidence](docs/WIND-WAKER-BOOT.md).

Owner checkpoint, 2026-10-24: defer the remaining BIOS audio/frame-time problem,
file it on GitHub, and proceed with a fresh private `windwakerrecomp` title
repository. Use the matching Wind Waker decompilation as annotations, following
the SMW structural-metadata workflow. This does not mark the BIOS gate passed.
See [the deferred issue record](docs/BIOS-TIMING-FOLLOWUP.md).

The BIOS audio gate still FAILS. Native text/GX submission, matrix operations,
RGBA blending and the firmware's vector animation curve reduce repeated guest
instruction work. Fixed-field `bios-curve107-h-h-h` matches all five baseline53
framebuffer captures and the complete 30-second PCM byte-for-byte, with
565,804,809 native DSP instructions and zero CPU/DSP fallback or misses.
This is correctness evidence, not sustained delivery qualification.

Paced `bios-runtime102` reaches 59.916 VI Hz for 30 seconds on the cube with
zero underruns. Options reaches 60.070 Hz over 10.2 seconds but a temporary
slowdown still causes eight underruns; the whole route has seven presentation
gaps over 25 ms. More CPU headroom is needed. Broader generated-shard LTO
(`bios-ipl-lto104`) regresses to 42.571 Hz / 555 interval underruns on Options
and is reverted. Ordinary O2 generated objects and small-runtime LTO remain.
The later `bios-matrix111` run holds all four non-card menus at normal guest
speed with zero underruns for 30 seconds each. Full card stays clean through
122 seconds, then reaches 18 underruns by 142.36 seconds, averaging 59.864 VI
Hz and 13.95 ms CPU/field. The whole route records 27 gaps over 25 ms, maximum
33.804 ms, so it fails the full delivery gate. No memory leak has been shown.
Priority diagnostic112 observes main/base priority 17 in all 165 samples;
the suspected MMCSS quota effect was not established and no policy changed.

Host contention also affects earlier evidence: `bios-menus90` ran while
another game used 75% of the 3080Ti. Vulkan91 and low-power-adapter92 both
failed delivery; neither is the default. The other game was absent in two
post96 observations, and later Options failures remain. No other application's
process or configuration was changed. The default remains D3D12 with the
high-performance adapter preference. Explicit low-power selection is only a
per-process diagnostic.

Earlier measurements:
`bios-stall82` passes the cube for30s:59.924 VI Hz,8.96ms CPU/field,zero audio
underruns and no presentation gaps over25ms. Full card90s still fails:
59.188 VI Hz,13.95ms CPU/field,265 underruns and56 gaps over25ms. The largest
486.57ms gap includes only0.44ms graphics readback; additional CPU work and
host scheduling still need attribution. All CPU/DSP native journals are complete
with zero interpreter execution or misses. No sustained audio fix is claimed.

Visible/audible owner QA reached the full
formatted card manager, a heavier workload than the automated format prompt.
`bios-visible77` measured 41.39 VI Hz and 6,542 underruns over 120 seconds there;
the root cube passed its 30-second interval at 59.95 Hz with zero underruns.
Native glyph/quad work reduced main-thread card cost from 21.15 to 17.11
ms/field (`bios-font79`), but 50.07 Hz / 3,284 underruns over 90 seconds still
fails. Additional native GX setup passed firmware oracles; `bios-gx-sdk80`
also fails at 47.24 Hz / 1,397 underruns over 30 seconds. Host contention varies;
these runs do not isolate its contribution. All three have complete journals
with zero CPU/DSP interpreter execution or native misses. Short hidden prompt
run71 had zero underruns over90s, but retained75 failed again over300s; no
sustained fix is claimed. The process-local Windows power-policy A/B76 did not
improve the failure and no production policy override was adopted.

The current ROM-free suite passes 56/56 checks (8.53s), including optional history
availability and continuing execution/framebuffer counters with history disabled.
Current native text/GX firmware tests pass2,240 glyph cases,16 encoding getters,
1,024 quad submissions,4,096 TEV orders,2,048 texture loads and2,048 SU batches
against actual supplied firmware, including live-code mutation rejection.
Another512 single-line layout cases match exact outputs/ABI; its HLE timing
estimate differs by at most99 guest cycles in that oracle. Another4,100
multiline/wrapped/line-cap cases match exact outputs/ABI (largest timing estimate
difference2,640 cycles,about5.4us). Native cached glyph placement and common
GXBegin each pass2,048 exact geometry/stack/FIFO/flags/cycle cases. Unsupported
inputs retain original static firmware execution.
Additional firmware math checks pass 8,000 exact rotation/translation cases
and 2,000 each rotation-only, scale, inverse-transpose, RGBA and animation-curve
cases, including caller ABI, cycle cost, supported aliases and changed-code
rejection. Full route107 passes exact captures/PCM after these changes. Current
mixed-provider regressions and sustained pacing qualification remain pending.
Graphics fidelity differences remain open.
Neither the pristine BIOS gate nor the broader goal is complete.

## Active integrated-runtime work, 2026-10-23

Immediate owner priority: finish a pristine BIOS implementation first. Validate
real reset/IPL boot, full guest speed, no frame drops or rendering artifacts,
responsive input and sustained audio. Wind Waker work is deferred until BIOS
acceptance passes. Both LLE correctness and HLE performance implementations
are required behind interchangeable caller contracts; current runtime and donor
APIs are replaceable, with no inherited compatibility requirement.

Owner-authorized development workflow: machine builds/runs now default to
native-first execution with interpreter fallback, durable content-based miss
capture and session summaries. `--strict` selects a separate retained executable
and build receipt that stops before interpreting a miss. Final acceptance still
requires zero fallback; development fallback is not a speed or correctness pass.
Native DSP AOT is now implemented under `beads-dvy.1.2` as current BIOS work.
The machine-native CLI now selects AOT by default; `--dsp lle` retains the
functioning interpreter floor. Rebuilding/qualifying the ordinary default
artifact with the latest audio work is still pending.
See [DSP-AOT.md](docs/DSP-AOT.md) for reproducible generation and checked scope.

The optimized BIOS is the CLI default. Independent build-time graphics,
firmware and clock provider groups preserve HLE internals and permit mixed
compositions. All eight strict CPU configurations complete a fixed-field
five-screen BIOS route with zero interpreter/native misses. Firmware and clock
substitution gives exact captures and PCM; graphics differs visibly and its
visual equivalence remains open. Actual compiled identities and separate build
receipts prevent a request from silently selecting another composition.
See [BIOS-SERVICES.md](docs/BIOS-SERVICES.md).

The real DSP AOT BIOS route executes 565,765,101 native DSP instructions with
zero CPU/DSP fallback or misses. Its five captures and captured 30-second PCM
are byte-identical to the interpreter run. Public synthetic native execution
and exhaustive decoder checks pass. This is bounded correctness evidence.
Paced `bios-aot-delivery49` passes its 20-second cube interval at 59.96 VI Hz
with zero underruns/drops or presentation intervals over 25 ms. The card
interval still FAILS at 46.82 Hz with 947 underruns. Pristine BIOS acceptance
remains incomplete. No game work was performed for this service-composition
and DSP implementation.

Final service/AOT regression: `bios-contract-aot51-*` completes all eight mixed
compositions with zero CPU/DSP fallback or misses (565–579 million native DSP
instructions each), exact firmware/clock frame/PCM comparisons and the same
open graphics differences. Fixed an actual mixed-build defect where clock
observation barriers were tied to the graphics provider. The current ROM-free
suite passes 52/52 checks (latest 4.70 seconds); this supersedes the historical test
counts below.

The ordinary no-profile CLI build is rebuilt and `bios-default52` completes all
five screens with zero CPU interpreter execution/misses. Its frames and PCM
match the strict AOT matrix baseline exactly. BIOS exception-vector generation
now uses a separate BIOS-only directory, excluding an older cached title-vector
module from preparation and linkage. The native GPU library remains byte-identical.
`bios-aot-isolated53-h-h-h` verifies the isolated BIOS-only strict CPU/DSP AOT
build: 565,765,101 native DSP instructions, zero CPU/DSP fallback or misses,
and exact five-screen/PCM agreement with the ordinary default.

The ROM-free suite passes 47/47 checks. The shared production dispatch policy
is exercised with a synthetic native -> missing instruction -> native route:
development retires the missing instruction and resumes native execution;
strict records the same miss with zero interpreted instructions. Repeated
misses deduplicate, changed code at the same PC produces a new verified page
capture, and incomplete journals cannot establish zero fallback. Integrated
`bios-native-fallback37` reaches actual cube/card frames with advancing CPU,
VI and XFB counters; `bios-native-strict38` reaches the actual cube menu.
Both report zero CPU interpreter instructions/native misses on those routes.
Final capture-start record checks (`dev-final39` / `strict-final40`) also exit
cleanly with complete zero-count journals. No BIOS performance pass is claimed;
the six-second card interval in fallback37 still underruns (210 additional).

Further development coverage (`bios-menu-coverage41`) traverses Options settings,
the Sound selector, Calendar date/time settings and the Memory Card format prompt
in one real-reset run. Actual frames and CPU/VI/XFB observations are retained,
with a field-counted input recipe. The complete 180-second journal reports zero
CPU interpreter instructions and native misses. No settings edits or card format
were performed. This does not establish every BIOS route, persistence, pristine
visuals or full speed. A normal-cache card-screen host sample is retained for
cost attribution; its suspension overhead makes it unsuitable as pacing evidence.

BIOS work now reaches the actual menu through our integrated retail-GX/Aurora
service with zero interpreter instructions and zero unresolved native misses.
Fixed DLL dependency loading, FIFO trace saturation, the IPL's two raster
origins, EFB partial clears, VI-only composed presentation and valid two-row
texture matrices. Actual GPU tests cover these exercised contracts. The dark
cube face was a rejected texture-matrix defect; filled glass now renders.
See [docs/BIOS.md](docs/BIOS.md) for the implementation boundaries.

**BIOS speed/visual/audio acceptance is still incomplete.** Earlier paced
cube-menu runs measured roughly 26–53 VI fields/sec with underruns. GPU
readback polling was a major cost; CPU saturation and Below Normal launch
priority also caused stalls. Those are failures, not handoff evidence.
Instruction-derived timing exposes a hot firmware event wait (69% of dispatches
in a 30-second census). A build-selected native wait now passes a differential
instruction test and runs in the integrated BIOS, but still fails sustained
speed/audio qualification. `bios-native-idle16` measured 35.3 fields/sec with
competing host work; an Above Normal experiment did not resolve it. Host load
has not been isolated as the cause. The adapter's per-band staging flush and
full-EFB readback were major costs.
ROM-free Windows checks pass 41/41 (39.17s under competing host load).

Combined cropped GPU copies and recorded partial clears now pass actual GPU
contracts on D3D12 and Vulkan, with GPU validation/robustness enabled. The
initial resize/attachment bug was fixed. The three-minute D3D12
`bios-native-batched19` still FAILS: 55.7 VI fields/sec overall, 2,647 audio
underruns, and visible timing gaps even where late mean cadence reaches 60Hz.
Unpaced Vulkan `bios-native-vulkan21` reaches only 58Hz on the steady menu;
it does not solve the gate. Windows auto therefore remains D3D12. A bounded
native FIFO batch and corrected sub-two-millisecond pacing wait now pass the
42/42 ROM-free suite (10.88s). `bios-native-fifo23` improves unpaced steady
menu throughput to 63.9Hz. `bios-native-paced24` measures 59.93Hz in a 32-second
cube-menu interval with zero device underruns/drops/waits, but opening Memory
Card drops to 36.3Hz and underruns. This remains a FAILED BIOS gate. The
card-screen profile identifies substantial matrix-copy/concatenation cost
through paired-single helpers; native SDK service replacements are next.
No pristine-BIOS handoff is claimed.

Native matrix copy/concatenation services now pass the caller-contract check
and 4,000 actual-firmware instruction-oracle cases (copy exact; largest tested
concatenation difference 0.0000191). They do not establish a speed pass:
`bios-native-math26` still measures only 32Hz on the card prompt and underruns.
A 1,024-cycle generated-loop experiment (`quantum27`) also fails at 29Hz.
The native build now batches device servicing across short CPU blocks with
MMIO ordering barriers. Its cycle-conservation/reentrant-flush check passes;
`bios-native-scheduler28` boots and preserves the actual card prompt, zero CPU
interpreter/miss counters, and retires all 45,729,182,865 queued device core
cycles with zero pending debt. It still FAILS at 36.9Hz with audio underruns.
Diagnostic host sampling (`sample29`/`sample30`, not pacing evidence) resolves
GPU-service PDB symbols and finds repeated XXH3 texture-content hashing at
8.8% of main-thread samples. The donor supports texture dirty epochs, but this
adapter has no observer yet. A coherent CPU/DMA write-notification interface
is needed before enabling that cache path. Generated RAM stores are inline,
so instrumenting bus functions alone would miss texture writes. Instruction
visibility is separate: the existing `icbi` path invalidates native code.
The earlier suspicion that every raw store needed immediate code invalidation
was not established as a defect. Native Windows write-watch now passes raw
store, block-copy, alias and crossing-page epoch checks; its GPU integration
passes actual cache-reuse, CPU texture rewrite and unavailable-provider checks.
The portable path continues to hash actual bytes. The ROM-free suite passes
45/45 checks (latest 3.41s; earlier 13.28s). Additional actual GPU checks pass CPU rewrites over
EFB-copy shadows, with both tracked and unavailable epochs. A rebuild of the
current LLE source (`bios-lle-epoch33`, instruction-derived timing) reaches the actual
cube menu and advances 1,180 VI fields / 3,487 XFB publications, with zero CPU
interpreter instructions and native misses. This is a functioning-floor check,
not a speed or matched-frame visual comparison. `bios-native-epochs31` reports
2,491,973 generation hits
and only 29 content hashes, but still FAILS: its menu interval averages 60.09
VI fields/sec with no new audio underruns yet has a 53.8ms presentation gap;
the card interval reaches only 29.93Hz, with 2,075 new underruns, 33.42ms mean
frame time and a 149ms gap. Both intervals retain zero CPU interpreter
instructions and native misses. Actual menu/card framebuffer captures and
frame analysis are retained. A separate diagnostic run (`cache-sample32`)
enables full texture verification and reports no stale-cache detections on
this bounded route; its sampling/hashing overhead is not speed evidence.
The native build now fixes synchronous DSP/device execution, so the old
experimental DSP-thread setting cannot introduce a concurrent writer during
a service entry. `bios-native-sync35` verifies that selection with the old
setting requested, actual menu/card captures, zero CPU interpreter/miss
counters and no stale-texture reports. The BIOS-only native link omits the
unused large title DOL/REL objects. `epoch-only34` still fails at 42.3Hz on
the card screen, with 1,102 new underruns in 20 seconds. Query-boundary Windows
thread CPU-time diagnostics in `hosttime36` measure 30.5Hz and 2,046 new
underruns in 30 seconds; the main thread consumes 29.6ms CPU per field (90.3%
of wall time). Waiting/preemption alone cannot explain the failure. These
measurements require attribution in the current cached build before choosing
the next optimization; they do not identify the CPU compiler as the sole cost.

The owner rejected a separate donor demo as a handoff. The active acceptance
target is smooth BIOS and Wind Waker under the integrated machine, with native
CPU execution, functional native saves and measured sustained cadence/audio.
That target remains **incomplete**. The old comparison route does not close it.

The current implementation adds a proper disc-derived REL catalog and
relocatable native instruction bodies. The actual guest OSModuleInfo list owns
placement and relocation; native binding validates live immutable instruction
bits and executes the patched operands without an interpreter. Synthetic native
code matches the ISA reference for arithmetic, loads/stores, branches and FPU
exception addresses at different placements. Binding tests cover relocation,
reload, changed-code rejection and invalid guest metadata. Eight actual loaded
REL sections from the strict boot failure match the new masked identities,
including `d_a_tsubo` at `0x80F091B4`. All 415 original-disc modules are generated;
the full optimized strict machine build completed. Real REL execution
and title/gameplay acceptance are not yet established by these tests.

The compiler's ordinary output remains byte-identical across all 631 IPL and
825 DOL C/header files after adding relocation support. Parser checks reject malformed REL and
Yaz0 input. The build now selects the RELEASE generated-code profile and DSP
LTO, replacing the prior development settings; no speedup is claimed yet.

`machine-native` is the developing integrated graphics build. It adapts the
pinned donor's retail FIFO frontend and Aurora/GXCore into a service library,
without the BlueWake executable, title startup or CPU runtime. The existing
machine retains reset, firmware, CPU, RAM, FIFO DMA, interrupts, VI, disc,
persistence and DSP/audio. The library uses a fixed C ABI and synchronous
machine-owned resource callbacks. LLE GX remains available in the other builds.
The new library builds. An actual D3D12 retail FIFO check passes black/red
GPU copies and a blue quad into the machine-memory callback with an empty
shader cache. It verifies ordered copy destinations, PE completion after
memory copies, and RGBA8 AR/GB tile planes with preserved stride padding.
Malformed display lists are rejected; shutdown/unload completes. These checks
caught host GXInit overwriting guest clear, asynchronous fallback shaders
dropping first draws, and premature trace-based PE completion. Native texture
copy encoding now covers the donor's color/channel/depth layouts; actual depth
and other format routes still require qualification. Integrated BIOS/game boot
remains unqualified for speed and gameplay. The ROM-free Windows suite passes 41/41 checks,
including native REL generation/binding and tiled-copy edge cases.

## Local checks, 2026-10-23

| Check | Result | Evidence / limit |
|---|---|---|
| Fresh repository and source-only donor layout | Passed | Old source repositories preserved; exact donor pins retained |
| ROM-free compiler/device/bootstrap suite | Passed | Windows 36/36 (8.57s); Linux 36/36 (13.03s), including guest-PC namespace, vector content verification and bounded silent PCM capture |
| Cold BS1 compilation without old generated source | Passed | Recompiled only supplied firmware's BS1 body |
| Actual reset/BS1 EXI DMA vs offline descramble | Passed | Both CRC32 `6C7F77B0`; byte comparison of `0x16FFE0` bytes passed |
| Real stage-two execution installs syscall handler | Passed | Bootstrap interpreter ran actual loaded code; valid captured syscall vector |
| Real IPL cube/menu pixels and input | Passed, bounded | Actual screenshots and advancing CPU/XFB publications; DOWN rotates to card face, A opens actual card manager |
| Strict static Gekko IPL/menu/card route | Passed, bounded | Real reset through menu and actual card formatting: zero Gekko interpreter instructions and zero native misses; 386M+ dispatches observed |
| Separate reference host build/run | Passed, bounded | Current strict reference executable also reaches actual IPL menu; 102M+ dispatches and 1,200+ framebuffer generations, zero interpreter instructions/misses |
| Upstream Aurora display ABI/GPU/lifecycle | Passed, bounded | Actual Vulkan GPU black/white/red readback plus clean shutdown/unload; not a GX device HLE or game-performance claim |
| Aurora host on actual real-IPL route | Passed, bounded | Real XFBs submitted through the native ABI; menu input, 2,800+ actual host draws and clean shutdown |
| Native donor dependency/source identity | Passed | Pinned BlueWake/RecompCore/DolRecomp; generated composite digest verified by donor |
| Native Wind Waker comparison route | Passed, bounded | Rendered Outset Island, player movement and opening completion; 23,000 retraces, 151.828 seconds, unpaced and interpolation off; audio/endurance remain unqualified |
| Card formatting and restart persistence | Passed, bounded | Actual guest reports formatted; 16MiB image validates with zero entries; cold restart opens it with 2,043 blocks free and zero Gekko fallback |
| Real IPL/DI/apploader/title transition | Passed in coverage build | Real retail apploader reaches native DOL entry `0x80003140` after live-byte verification; actual Wind Waker title screenshot, with visible renderer defects |
| Strict native BIOS/apploader/DOL entry | Passed prefix | Real retail boot activates native DOL entry with zero interpreter instructions; guest-installed IPL/title handlers and boot callbacks use content-verified native code |
| Strict native Wind Waker title route | Failed gate | Expanded modules still stop at uncompiled REL code `0x80F091B4`, before interpreter execution; complete REL binding/coverage remains open |
| Silent real-DSP PCM capture | Passed, bounded | Stereo s16, 32kHz, 960,000 frames; nonzero signal and valid WAV; speaker device disabled; fidelity unverified |
| Ten-minute Wind Waker graphics/audio/save route | Unverified | Requires rendered gameplay and persistence evidence |
| Independent Dolphin/pureikyubu comparison | Unverified | Shared source ancestry must be disclosed |
| Linux ROM-free compiler/device tests | Passed | GCC portable build and 36/36 CTest checks, 13.03 seconds |
| Linux full IPL host | Unverified | Imported reference host still has Windows-specific execution/diagnostic code |

## Architecture clarification

The owner's latest instruction fixes the primary direction: native/static CPU,
real BIOS/reset boot, upstream Aurora preferred, and HLE opt-in at build time.
BlueWake is now named `windwaker-comparison`; it is retained as a separate
comparison/donor build, not as the machine architecture. The additional
`bios-aurora` target uses that same native firmware/device execution with an
upstream-Aurora display/input adapter at a fixed C ABI. It does not yet claim
whole-GX HLE or a performance improvement. Its display/input boundary has been
qualified on the exercised IPL route; whole-game replacement contracts remain
open. The current CPU emitter is the salvaged DolRecomp component, not a newly
implemented compiler or an adopted ModernGekko runtime.

Evidence directories under the work root include `sessions/aurora-static-menu2`
(strict menu, card format, PCM), `sessions/aurora-card-reload` (cold card reload,
then the expected strict apploader stop), `sessions/aurora-disc-discovery`
(explicit coverage BIOS-to-title route), and `sessions/donor-rendered2`
(actual donor Outset captures and logs). The donor writes PPM data even when
given a `.png` filename; the `*-view.png` files are verified format conversions.

Bulk build/evidence root for this session:
`G:/Temp/Codex/gcnllr`. The reference logs are in `reference/logs`; native
builder logs are in `native/logs`. Generated firmware and game artifacts are
private and are not committed.

No source was published, no upstream message was sent, and no release artifact
was distributed. This is not an exhaustive hardware or full-game acceptance
claim. The unavailable additional sonsegajp siblings remain an unverified donor
lead rather than implemented multi-title support.
