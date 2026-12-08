# RecompCore machine integration

Current qualification: the integrated real-boot/Outset route is functioning,
but normal speed and headroom remain unqualified. Recent alternating native
CPU-module comparisons measure about 24--30 actual game updates/sec under
changing load; the separately measured donor reaches 61.737 with documented
workload differences. See [the current burndown](PERFORMANCE-BURNDOWN.md) for
identities and limitations. The immutable GPU-XFB ownership refactor passes
isolated contracts, including cached-texture observation, while its full
native host/module builds and gameplay comparison are still pending.
The 14.2324/sec result below is the older implementation that motivated this
replacement, not the latest integrated route's measurement.

The intended fast provider adopts the cooperating BlueWake/RecompCore execution,
memory, gather pipe, scheduler, DSP HLE and Aurora systems. Real firmware boot
and guest-driven module loading must work inside that system. Continuing to
wrap its CPU code in the previous machine's hot execution and device paths has
not delivered the required speed.

The current integrated Clang candidate measured 14.2324 game updates/sec,
60.462 ms of main-thread CPU time/update and 1,474 audio underruns over 21.008 s.
Host CPU busy time was 54.35%. CPU/DSP interpreter and unresolved-miss counters
were zero. This fails normal speed and headroom. Evidence:
`<local-workspace>` and `ww-profile037`.

The donor's shipped startup cannot be retained as our boot route: it loads the
DOL, manufactures low-memory boot state and preloads relocated REL data.
Replace those operations with actual reset/IPL/DI/apploader and live REL loading.
Its host also contains game addresses and behavior that belong in title packages.
Do not reset or replace the guest state when boot reaches the title.

## Implemented boundary

`src/recompcore` now builds the actual pinned RecompCore CPU ABI and memory
helpers with the functioning EXI/RTC/card device implementation. EXI takes an
explicit memory/clock/observation contract instead of requiring the old CPU
structure or memory bus. The existing LLE caller uses `exi_cpu.c`; the donor
caller uses its real CPU and MEM1 directly. No CPU-register copying, per-block
legacy dispatch or RAM proxy is needed at this boundary.

The firmware service owns a descrambled copy of the supplied real IPL, serves
the true reset ROM window and physical/cached EXI aliases, and performs DMA
into the native CPU's actual MEM1. Memory journals and dirty notifications run
before transfer-complete publication. Cold reset clears MEM1 and starts at
`0xFFF00100`; it installs no DOL, low-memory globals, vectors or captured payload.

ROM-free integration checks exercise the complete BS1-shaped 0x16FFE0-byte
EXI transfer, compare the transferred bytes and ROM mapping, check untouched
bounds and validate memory publication before completion. A separate existing
LLE-caller test checks ROM/SRAM DMA and its actual cycle-based RTC observations.
These tests do **not** execute BS1 instructions or establish a BIOS boot.

The next real execution gate now passes on RecompCore: native reset at
`0xFFF00100` executes the original BS1 and reaches `0x81300000` after its own
EXI transfer. All transferred bytes match the descrambled original (CRC32
`6C7F77B0`): 13,188 native dispatches, 98,514 guest cycles, zero CPU interpreter
instructions, native misses, unsupported instructions or unsupported I/O.
This also passes in the complete donor dependency graph with native DSP HLE
enabled. Its seven HLE updates exercised no DSP mail or PCM workload, so this
is not DSP audio qualification. Evidence is
`<local-workspace>`.

`tools/recompcore_firmware.py` compiles firmware to the actual native CPU ABI.
Supported SPR/cache operations formerly emitted as donor fallback calls are
resolved to native semantic calls at generation time. Unknown operations still
stop. The complete coverage input is tied to the original real-boot receipt;
its captured code is compiler input only. No captured RAM, vectors, DOL or REL
data are installed by the new machine. Stage-two captures legitimately include
initialized globals/BSS and are not expected to equal the initial DMA in every
data byte; the separate real-reset gate checks that DMA in full.

`tools/recompcore_build.py` attaches our machine to the pinned donor dependency
graph and checks actual generated-source hashes before and after building.
The audio provider reuses the DSP HLE, ARAM and AI/DMA service stack. Native
firmware FP/PSQ helpers come from the donor's composite generation. The VI beam
and register device can now run without the old CPU or host presentation, with
scanout owned by the new machine. The complete Clang stage-two build now runs;
the bounded boot/control evidence below supersedes the earlier bring-up state.

The native machine now also wires the donor DI/SI register devices, controller
wire format and original-disc DMA without SDK boot fabrication. The new
graphics boundary connects the existing RecompCore/Aurora service to actual
MEM1 gather bursts, CP FIFO pointers, PE completion interrupts and VI scanout.
The register devices run without the old CPU structure. Native clock registers
now advance DEC and deliver its real guest exception vector; native exception
unwind flags are cleared before executing the installed guest vector.

Four ROM-free boundary checks pass on both MinGW/GCC and Clang/MSVC ABI builds:
firmware-device transfers, DI/SI transfers/errors/input, GP/CP/PE memory and
completion ordering, and clock/DEC delivery. Graphics uses a renderer double in
this contract test; it does not establish actual GPU output. These original
contract checks do not establish normal audio, title execution or performance. Evidence:
`<local-workspace>` and its logs.

A development probe linked the retained fully compiled GCC firmware archive
to these current machine sources while the primary Clang build continued. It
executes real stage two and stops at its first DSP-control access at guest
`0x81336340`, after 13,819 native dispatches and 426,808 guest cycles; there are
no CPU interpreter instructions, native misses or unsupported instructions.
The probe deliberately lacks DSP/render providers, so this is an expected
unsupported-device stop, not a BIOS pass. Its archive predates the latest
compiler-profile receipt and is explicitly unsuitable as an accepted build.
Exact binary/archive/source identities and the failure log are retained under
`<local-workspace>`.

The native host now reuses RecompCore's complete Aurora/SDL audio-output
service through a checked generated adaptation. Original PCM cadence is
preserved: stretching is disabled, and unpaced benchmark delivery is explicit.
It records producer frames, SDL missing-data requests, the donor's separate
low-queue heuristic, dropped frames and queue state. `--mute` selects a
process-local dummy device; normal owner launches use the normal output device.
The dummy-device contract checks exact PCM submitted to SDL, rate changes,
missing-data observation and teardown. It passes, but it does not establish
audible BIOS/game audio. Evidence: `recompcore-system/audio-host041.json`.

`--debug-port PORT` enables a nonblocking localhost JSON interface on the
machine thread. Commands include `get_registers`, `execution_state`,
`audio_state`, `present_state`, `read_ram`, `set_input`, `screenshot`,
`insert_disc`, `eject_disc`, `pause`, `resume`, `checkpoint_field`,
`checkpoint_resume` and `quit`. Controller coordinates are integer bytes;
stick neutral is 128. Captures are actual current MEM1 XFB bytes decoded to
PPM; an existing path is never overwritten. Field checkpoints and captures
are diagnostic operations and must be kept separate from timing benchmarks.
Development builds also keep always-on rings with nothing to arm. Each
`frame_costs` row carries `counters`: native and interpreted instructions,
dispatches, misses, function services, scheduler services/credits, `enter`
calls, frame-slot and timebase waits, clock commits by origin and frame-slot
wait outcomes (bails and completions). `exception_events` (`limit`, `rare`)
returns exception entries with vector, SRR0/SRR1, MSR, r1, r3, LR, current
thread/context, delivery path and the last native entries; `rare` keeps
vectors other than external, decrementer and system call. `miss_sites`
(`limit`) returns native-to-interpreter transitions by site/target/reason,
ranked by interpreted instructions and by events. Start a free run with
`--debug-port PORT --hold-for-query --guest-seconds N`: after the bound, a
quit or a stop, the process keeps answering queries until `quit`.
Transport tests pass on Clang/MSVC and MinGW, including exclusive capture-file
creation, strict numeric input and checkpoint control. Their guest counters
and framebuffer are synthetic fixtures, not BIOS execution evidence.
Evidence: `recompcore-system/debug041.json` and `logs/test-debug-gcc041.log`.
JSON parsing reuses the pinned dependency's BSD-licensed picojson; its license
remains in `RecompCore/Externals/picojson/LICENSE` and must accompany delivery.

The firmware wrapper now uses the donor's native dispatch, including physical
MEM1 aliases for real exception vectors. DSP/PCM advancement precedes VI host
presentation, retaining the donor's scheduling order. Physical MEM1 accesses
with translation disabled resolve to the actual native RAM. PI reads observe
the real VI source without the donor's unused synthetic VI bank clearing it.
The normal builder produces the complete source-identified native executable
and copies the GPU's private DLL closure as well as SDL and the service DLL.

### Actual native BIOS boot and controls

`native041/run-015` isolated a FIFO wrap defect: PI kept the SDK's raw END
`0098307C`, while CP masked it to `00983060`. The writer never wrapped, the
reader consumed stale ring contents, and the BIOS slept in `GXDrawDone` after
nine completions. PI FIFO base/end/write-pointer accesses now apply the same
hardware physical/alignment mask as the maintained floor. The regression test
uses an SDK-style unaligned END and ignored high bits through the actual I/O
entry before checking both pointers wrap and the submitted bytes match.

`native041/run-016` executes 20 guest seconds, delivers 1,181 draw completions
and drains the frontend without a retained partial command. Its actual frame
exposed a BIOS fatal error rather than a menu. RequestError incorrectly encoded
the cover-open state as motor-stopped. The drive now keeps lifecycle state and
sense data separately, follows the floor's reset/read-ID transitions, and
reports `01023A00` for a read with the cover open. Tests include sense clearing,
disc change, reset, read-ID prerequisites and actual disc DMA.

`native041/run-018` clears the first-boot settings prompt with real controller
input and captures the BIOS menu at field 900 and Calendar at field 1100. It
executes 24 guest seconds with 1,420 presents and 235,819 native draws; CPU
interpreter instructions, native misses and unsupported instructions/I/O are
all zero. PCM is produced by native DSP HLE. Captures are decoded actual MEM1
XFBs. This unpaced checkpoint run drops excess queued audio and reports some
missing-data requests; it does not qualify normal pacing/audio, pristine
visuals, endurance or gameplay performance. New console-device defaults reuse
BlueWake's valid SRAM image and seed RTC once from the host; IPL still reads
them through EXI. File-backed SRAM/cards remain to be connected on this stack.

### Shared native storage and retail apploader

`--module ABSOLUTE_LIBRARY --disc ISO` selects the donor's module-owned CPU and
32 MiB backing allocation before reset. Hardware devices retain the real 24 MiB
MEM1 extent. The loader validates CPU/module ABI, title ID and storage geometry;
it installs no guest executable bytes. `module-storage042` passes the original
BS1 gate on those objects, and `native041/run-020` captures the actual BIOS menu
after ejecting the initially attached disc through the debug interface before
resuming reset. There is one CPU and MEM1 throughout.

`tools/recompcore_apploader.py` compiles the disc's real first stage and identified
guest-installed boot callbacks. These are compiler inputs, never startup RAM.
Static instruction-word guards allow adjacent apploader data to change while
rejecting execution of different code. They compare against a compiled literal
before its native operation; there is no runtime opcode decoder or JIT.
DMA and guest I-cache observations revoke image validation. The extra 76-byte
cache-flush callback was captured from real native boot at `812FFF80`, with its
surrounding mutable stack data excluded from the compiled range.

`native041/run-026` executes both apploader ranges, reads the DOL through real DI
and reaches `80003140`. `run-027` then executes the donor game module through its
chassis loop on that same CPU/MEM1. Live DOL chunks verify against module hashes;
cache/DMA invalidation revokes cached checks. Module edges yield for actual PI,
decrementer and terminal conditions. The firmware dispatcher is no longer used
after title entry, preventing stale BIOS/vector candidates from masking title
coverage gaps.

The first title turn stopped at an unsupported HID0 read at `803031F0`, with zero
interpreter execution or native misses. `tools/native_module_system.py` resolves
literal privileged operations at build time while retaining donor successor and
direct-call structure. Six DOL files were adapted and rebuilt. Run 032 executes
OS setup, native physical syscall/MMU setup and actual guest-installed exception
handlers, then stops at the first live REL at `80ADD274`. The additional boot
images compile original DOL text at its physical address and bounded actual
installed vector code; they install no code or boot RAM. Original files, transformation hashes and build
logs are retained in `recompcore-system/module-system042`. The original packaged
BlueWake module remains unchanged at SHA-256
`ede14c5f80e08f77ddef596c3df00544c982b43ab5f07b4eb781b2cc06405854`.
No new-stack gameplay or performance pass follows from this boot evidence.

### Live native REL binding

`src/recompcore/rel.c` observes the actual OSModuleInfo list at `800030C8`.
It binds original module/section IDs and sizes to the guest's placement, verifies
disc-derived instruction words with masks limited to relocation operands, and
indexes every owner of a code page. Cache/DMA invalidation revokes verification;
live list and section checks reject an unlinked or moved module even when its
old bytes remain in memory. This is metadata observation, not module loading.

`tools/native_rels.py` adapts optimized donor REL C to actual PC/LR/CIA values
and reads linked REL16_LO/HA and REL24 operands for fixed native operations.
There is no runtime opcode decoder, code generation or canonical-data preload.
The donor's fixed CPU/MEM1 and local precharged/lean block execution remain.
Cross-chunk REL direct calls currently return through the resolving chassis;
DOL direct-call code is unchanged. This temporary restriction needs performance
measurement and further optimization, not acceptance by assumption.

Earlier native run 033 binds module 1 at `80ADD274`, executes its prolog and proceeds to
the next missing live module at `80EEF654`: zero CPU/DSP interpreter execution,
zero unsupported instructions/I/O, one native miss, one binding/verification,
zero REL identity rejections. Its 608 presents include BIOS/boot output; this
does not establish WW gameplay. The bounded unpaced probe has audio queue drops
and underruns and is not an audio-delivery pass.

All seven current ROM-free boundary tests pass with both GCC and Clang/MSVC,
including new adjacent-page REL ownership, signed relocation eligibility,
opcode rejection, unload and same-ID rebind cases. A separately compiled
native-operand test executes three placements, three data addresses and both
branch directions, checking actual PC/LR, signed address effects and unchanged
precharged cycle cost. Private adaptation originals, hashes, build receipts and
logs are under `recompcore-system/rel043`; actual boot evidence is under
`recompcore-system/native041/run-033`.

### Full REL/title route and current performance limit

`rel043/built.json` now identifies the complete 415-module, 542-source adaptation
(190,143 relocation sites). Both entry bodies and extracted native loops retain
actual placement bias. The compiled operand checks pass with GCC and Clang.
`native041/run-038` executes 80 guest seconds from actual reset to the animated
Wind Waker title, binding/verifying 18 live modules with zero identity rejects,
CPU/DSP interpreter execution, native misses or unsupported instructions/I/O.
Its DLL SHA-256 is
`2ebc85c5b3035f0dcce48cf5a4b74ac1614b8b9e3ac1f6b48fe28de2387841ed`.

The direct-call and gather-word/byte handshakes are enabled. The run records
430,047,603 safe boundary skips. Firmware and boot images also use the donor
execution chassis, bounded by actual VI, DSP, audio, GPU and decrementer
deadlines under the default 16,384-cycle cap. These counters do not prove speed.
Cross-chunk REL direct calls and additional donor native math/J3D/skin/game-math
hooks remain disabled. Title-specific hooks must stay optional in title packages.

The final measured title-only interval is 28.045 updates/sec over 13.906 seconds.
Controller scripts did not leave PRESS START, so this is not gameplay or a
matched comparison with the previous 14.232 gameplay updates/sec. The run has
1,303 missing-audio requests overall and fails audio delivery qualification.
No sustained-speed or 1.30x headroom claim follows.

The partial donor SI adapter differed from the functioning floor in calibration
reply bytes, clearing COMERR and beam scheduling. The new native peripheral
group now uses the floor SI device directly, independent of its CPU runtime,
while retaining the donor CPU, graphics and audio implementations. Focused
GCC/Clang tests cover transfer/poll separation, absent-port errors, recovery,
and scheduled RDST latching/clearing.

Run 039 validates the actual input correction: the same scripted START/A inputs
now load the copied native card's Outset save. Actual captures at fields 3322
and 3922 show Link moving from the dock to the beach. The run binds 70 live REL
sections with zero rejection, CPU/DSP interpreter execution, native misses or
unsupported instructions/I/O. This is a functioning mixed LLE SI/native donor
machine, not a complete provider-substitution gate. Its final gameplay interval
is 14.824 updates/sec over 26.781 wall seconds with 1,148 audio underruns. It
still fails normal speed. Further host profiling and matched donor comparisons
are required; title-only run 038 was not evidence of a gameplay speedup.

### Build-selected SDK providers and measured donor gap

The host now binds the existing donor matrix, vector, J3D transform and skin
provider handshakes. `tools/recompcore_build.py --sdk lle` disables those hooks,
leaving their original native guest bodies; `--sdk hle` enables them. Provider
guards retain the original bodies for unsupported arguments and internal
deadlines. The host verifies the entire main executable before permitting a
kernel, covering functions spanning several chunks. DMA/ICBI invalidation
revokes that approval. Code checks remain active; no guest CPU state is copied
between execution providers.

The donor v3 direct-call protocol now uses an inline, address-only approval
inside the longest contiguous fully verified main-code interval. Actual
terminal, interrupt and exception flags are still tested. RELs and other
addresses keep the ordinary path. A caller with address/register-specific
observers cannot opt into the simplified predicate; changing the observer
revokes permission. Tests exercise masks/interrupts, invalid/unvisited code,
interval boundaries, code invalidation, observer replacement and detachment.

`--title-math` separately enables the module's optional geometry/math group;
it is disabled by default. Its addresses and implementations reside in the
title module, not the generalized machine. The donor can preflight an internal
call with a read-only CPU view sharing the actual MEM1; such views are accepted
only with the address-independent observation contract. Other observers retain
the original guest body. This option remains an experiment, not a justified
default or a substitute for generalized service improvements.

All eight current boundary tests pass with GCC and Clang. Actual candidate 043
records 33,764,348 SDK readiness approvals and millions of successful native
operations. Candidates 044--046 boot, load the copied native save and exercise
Outset with zero CPU/DSP interpreter execution, native misses and unsupported
instructions/I/O. These are bounded routes, not full provider or game coverage.

| Actual rendered beach run | Updates/sec | System CPU busy | Process CPU ms/update |
| --- | ---: | ---: | ---: |
| SDK enabled, callback protocol (042) | 14.774 | 91.6% | 61.30 |
| SDK + inline protocol (044) | 19.946 | 50.9% | 45.04 |
| SDK + inline, sampling enabled (045) | 18.776 | 71.3% | 47.66 |
| Optional title geometry + SDK readiness shortcut (046) | 20.494 | 49.7% | 42.19 |
| Unmodified BlueWake, same save payload (bluewake-bench044) | 36.993 | 72.2% | 34.58 |

These host loads differ. No percentage speedup or acceptance pass follows.
Run 046 has 967 missing-audio requests over its 25.568-second measurement.
The CPU clock and simulation are unchanged: approximately 16.2 million guest
cycles and 1,067 emulated PCM frames per actual game update. The comparison
observes the annotated game-loop counter through the donor's exported MEM1,
without guest state writes. It reaches the same stage/room/save, with a nearby
beach position; scene/camera/input timing are not bit-identical.

Windows denied the kernel CPU profiler (`0xc5585011`); no policy was changed.
An own-child main-thread sampler records actual host RIPs, and the native module
was relinked with a symbol map (no native source regeneration). Its new DLL
SHA-256 is `654740753d98c9cfd77fd9b9287e987de51771397427720ce3d9c9674bd6ed07`.
Current mapped samples are retained in `native041/bench-045/mapped-profile.json`.
The hottest remaining generated chunks cover background collision/geometry and
GX SDK submission; this does not establish OS idle work as the principal cost.
Further precise guest-PC sampling and graphics-service timing are useful next.

The cooperating donor pipeline is still incomplete. In particular the renderer
has no connected GPU-visible memory generation provider and continues to hash
texture contents. The donor comparison has millions of generation hits and only
hundreds of content hashes. Correctly connecting all relevant write/flush
sources, and preserving the distinct GPU-copy write semantics, is required
before enabling that cache optimization. Current hashing stays in place for
correctness. Host OS/DVD/scheduling service adoption also remains incomplete;
profile evidence must determine its priority. Broad service/provider
substitution, normal title workflow, saves and sustained audio/headroom gates
remain open.

### Cooperating FIFO translation candidate

`recompcore_build.py --gx-worker threaded` now builds the native frontend and
GXCore translation on a cooperating worker, using RecompCore's buffer handoff,
capacity reuse and parse-outside-lock design. `--gx-worker synchronous` retains
the prior scheduling as a build-time comparison. Draw/texture/copy commands
remain ordered. GPU memory publications and PE finish/token callbacks are
serviced on the machine thread; the translator waits for their acknowledgement.
Drains, current EFB peeks, VI scanout and shutdown wait while servicing these
effects. The worker joins before Aurora/frontend/device destruction, and
parser/device errors propagate to terminal machine failure. One-KiB parser
slices preserve the donor trace ring and partial-command carry.

The default uses content hashing. The optional `--memory-cache watch` provider
is restricted to synchronous builds: it versions actual native writes through
Windows page protection, with an actual-content fallback on unsupported hosts.
Its ROM-free portable/native contracts and framebuffer equality checks pass,
but its first measured run was slower than hashing under different host load.
Reduced hash counts alone are not a speed improvement.

Guarded REL-to-DOL direct calls are restored for verified main-code addresses;
REL-to-REL calls still use the relocation chassis. All 415 modules rebuilt.
Synchronous run 051 measured 24.886 updates/sec, 31.275 process CPU ms/update
and 791 audio underrun requests/25.597 s at 18.1% system busy. Previous-module
run 052 measured 23.899, 36.373 ms/update, 856 requests/25.524 s at 29.8% busy.
These are bounded beach measurements, not a controlled isolated-gain claim,
normal-speed/headroom result or endurance pass.

Run 053 with the worker measured 29.719 updates/sec at 20.1% system busy,
32.819 process CPU ms/update, 112 underrun requests/25.472 s. It reaches the
actual dock-to-beach route with zero CPU/DSP interpreter execution and native
misses. Later run 054 disables synchronous-entry texture deduplication in the
worker (its stopped-writer premise no longer holds), and adds diagnostic GX
timers: 24.667 updates/sec at 40.4% system busy. These are not matched repeated
speed passes. Donor run 055 reaches 48.229 at 22.3% busy in a comparable beach
view. Full-speed/headroom, audible delivery and endurance remain unqualified.

The optional `--memory-cache visible` selects the donor's GPU-visible texture
publication contract: native DCBST/DCBF cache-line flushes and completed DMA/
GPU/device writes advance per-page generations. The pinned dirty-generation
service is adapted to atomics for concurrent CPU/device producers and FIFO
consumers. Raw CPU storage and GPU-visible publication are distinct; this is
not the stopped-writer Windows page-watch contract. Texture callbacks do not
memoize a generation across concurrent CPU execution. EFB-copy shadows retain
actual-content checks, so cached CPU overwrites cannot silently retain an old
GPU image solely because their page has no device-write stamp.

Run 058 records 11,272,965 actual native cache flushes, 2,499,924 generation
hits and 7,048 hashes, with correct bounded boot/movement captures and zero
CPU/DSP fallback/native misses. It measures 23.710 updates/sec at 58.2% system
busy while REL compilation competes, so no cache speed benefit is established.
This provider is not the default. Twelve prior checks plus its new concurrent
publication check pass on Clang/MSVC; worker and publication checks also pass
on MinGW GCC. Original donor licensing/provenance is preserved.

The generator now retains local native continuations at relocated REL24 calls
and a guarded in-module native call loop for live REL/DOL targets. Original
opcode/register operations and actual linked branch operands remain static;
host code identity, interrupts, exceptions, cycle budget and depth bounds still
force ordinary native chassis continuation when required. Compiled GCC/Clang
contracts exercise multiple placements, DOL/live-REL callees, local/extracted
entries, IRQ/budget deopt and callee exceptions. Native-call completion also
requires the original guest stack pointer: an inner frame can share the return
PC without having returned to the caller. Its negative compiled regression
fails before the fix and passes with the corrected GCC/Clang helper.
The complete 415-module rebuild is finished. A-B-B-A runs 061--064 compare
preserved prior calls (31.710 / 29.346 updates/sec) with new calls
(30.542 / 29.733), on the same host/providers at 17.4--24.2% system busy.
All real boot/movement routes retain 70 live REL bindings and zero CPU/DSP
interpreter execution, native misses or unsupported operations. No decisive
speed improvement is established. Source receipts, captures and the compact
comparison remain under `recompcore-system/native041`; correctness beyond the
bounded routes and full-speed/audio/headroom/endurance remain open.

Renderer teardown failure now remains terminal in the machine exit status,
including after a successful final draw/drain. Its regression check passes.

### Subsequent synchronization, copy and native-operand candidates

Drain-reason profiling distinguishes VI from PE/CP/EFB observations. A steady
5.02-second interval of run 065 records 697 ms in VI drains, 837 ms in PE reads
and 1,126 ms of worker copy work; these overlap. An experimental build-time
`--gx-sync cooperative` uses donor-style recording ownership for completed-XFB
scanout and status snapshots. The worker releases that lock before waiting for
machine-thread effects and reacquires it on success/failure. Run 066 and actual
GPU contracts pass their bounded routes. Alternating non-profiled 067--070 runs
do not establish a speed gain as load changes: candidate 22.963/23.639 versus
baseline 22.543/28.643 updates/sec. `--gx-sync barrier` remains default.

The adapted donor now can retain a packed EFB copy after its CPU materialization,
using the encoded output bytes as the expected hash and checking actual sampled
MEM1 plus layout on reuse. CPU overwrites and incompatible views invalidate the
image. Expected bytes cannot come from a later RAM snapshot after the CPU has
resumed. Actual GPU checks verify reuse, stale-write rejection and a red RGBA8
copy sampled as white I8 AR-plane bytes. ABI 6 reports hits/invalidations.
Run 071 reaches real boot/gameplay with zero CPU/DSP interpreter execution,
misses or unsupported operations, and 4,749 verified hits/2,336 invalidations.
Its 26.562 updates/sec at 28.0% busy is not a speed improvement proof. Fresh donor
072 reaches 61.737 at 25.6% busy; captures show nearly identical beach position,
but rendering-target/workload differences still need qualification. All sustained
speed/audio/headroom requirements remain open.

REL operand access also bypassed the donor's fixed-MEM1 arrangement by loading
through `cpu->ram`. A live-placement-bias Clang probe demonstrates extra
intermediate CPU PC/register stores. The new candidate keeps original static
opcode/register operations but reads linked operands from separate native data
tables. A module's preparation export receives actual linked bytes only after
full masked section verification; it never loads, links or edits guest bytes.
Invalidation, rebinding and current-build state loads require verification and
preparation again. A missing preparation hook fails before REL execution.
GCC/Clang compiled checks cover both live/table operands and fixed/portable
memory; the loader test checks actual rebind values and preparation rejection.
The full native rebuild is in progress. No gain or real-game pass is claimed.

### Native memory-card files

`--card-a` / `--card-b` attach existing raw cards to the actual EXI flash
protocol. No card is created or formatted automatically. Exclusive writer
ownership and atomic file replacement preserve the last committed image on
failure. Dirty pages coalesce into periodic guest-second writeback and a forced
shutdown flush; persistence failure is terminal. Tests exercise actual EXI
programming, DMA reads and close/reopen through both host compilers.
Run 036 captures the actual BIOS card browser displaying a copied Wind Waker
save. Read-only runs 036--038 preserve both original and copied image hashes.
Runs 074--075 now exercise an actual in-game save on a disposable card copy,
followed by fresh-process real boot/title/file selection, native raw-card reload
and SI-controlled Outset movement. The game completes its save; directory and
game-data blocks change, directory/BAT checksums and file chains validate, and
the fresh file-selection screen shows the updated timestamp. Original card
SHA-256 `f74d9bb2147eb737449ffcad5241f66052696f62e0622128524d4053438f3d03`
stays intact; saved/reloaded card SHA-256 is
`78ce7818e5d147b77d1142e0da4c9c0df9c8be1e114abdc340446295f15f6981`.
Both processes exit cleanly with zero CPU/DSP interpreter execution, native
misses and unsupported operations. This bounded paused/muted check uses the
preserved pre-operands CPU module with current services while compilation runs;
it is not speed/audio/endurance qualification and needs a final-candidate
regression. Evidence: `native041/save-reload074-075.json` and its two sessions.
File-backed SRAM is still pending.

Standalone boundary build:

```powershell
cmake -S src/recompcore -B <private-build> -G Ninja -DCMAKE_BUILD_TYPE=Release -DGCNLLR_RECOMPCORE=<pinned-checkout>
cmake --build <private-build> --parallel 2
ctest --test-dir <private-build> --output-on-failure
```

Pinned RecompCore: `338a3dbcdd384142f0fe40db44e0cd1d1b0c61e4`.
BlueWake and its full dependency/compiler identities remain in the donor locks.
Imported CPU, firmware-device and DSP code retain their applicable GPL licenses;
new original orchestration interfaces are MIT. No proprietary bytes belong here.

## Remaining integration

The measured BlueWake baseline is confirmed to have `BLUEWAKE_FIXED_CPU=ON`
and `BLUEWAKE_FIXED_MEM1=ON`, using module-owned CPU and 32 MiB MEM1 storage.
It uses the C backend, direct calls and gather pipe, with tuned Clang flags;
see `<local-workspace>` and `build.ninja`.
Preserve that cooperating execution/storage arrangement when integrating the
title. Firmware bodies still take a CPU pointer; title bodies use the selected
module-owned fixed state. Equivalent title execution performance is not yet
established.

Compile the real firmware/apploader for the native CPU ABI, connect the complete
donor machine services, and replace its direct-title/preloaded-REL startup.
Preserve ordered GPU readback and terminal-error handling. Move reusable service
ownership into the framework and leave title addresses/annotations in the title.
Keep each corresponding LLE provider functioning and prove mixed builds through
caller-visible comparisons and actual boot/gameplay.

This provider is not the default or a qualified gameplay host yet. The earlier
integrated executable remains available. Its slow performance is still an open
defect. All acceptance requirements in [GOAL-WIND-WAKER.md](GOAL-WIND-WAKER.md)
remain in force; standalone donor execution and synthetic tests cannot close them.
