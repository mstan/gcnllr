# Caller contracts and acceptance

Default `--render-pipeline retail` replaces the packet/frontend/GXCore
render preparation group with the pinned Aurora native command/render stack.
The machine still owns reset/IPL, CPU/MEM1, CP/PE effects, VI, persistence and
immutable display-copy ownership. The normal build resolves `auto` to `retail`
for Aurora and to `packet` for software graphics. Native Aurora translation
does not instantiate the packet frontend or GXCore state/vertex preparation
owner. It reuses shared GPU copy/presentation kernels. `packet` is an explicit
legacy comparison build, not the LLE floor. Software GX is the LLE graphics
replacement. No live switching is introduced.

Native vertex preparation (`--vertex-preparation planned`) is owned by each
CP/VCD/VAT format lifetime. Effective descriptor/format changes and reset
invalidate the plans; actual array strides and writer versions remain live
inputs. Direct geometry has no index bytes to scan. Indexed geometry scans only
its actual8/16-bit fields (including three normal indices for NBT3), checks
bounds and merges required extents into the native draw batch. `reference`
retains the donor per-primitive calculation at build time. Hardware473 passes
both providers; Card474 throughput is mixed/neutral, not a qualified speed win.

CPU instruction semantics remain the low-level static/AOT foundation. Native
SDK/font/GX services are HLE replacements with original native bodies available.
`firmware_cpu_build.py --native-calls` additionally adopts the pinned donor
call/return transform for actual firmware code ranges, without donor title
ranges or watch values. It retains the existing owner boundary predicate and
deadline/exception/depth checks. The original dispatcher remains buildable.
The synthetic compiled reference comparison and actual CPU476 boot/Card478 pass
on the exercised route. All three actual framebuffers match, interpreter/miss
counters remain zero, and the native edge counter advances. Throughput/CPU cost
are mixed/neutral, so native calls remain experimental. A later host-callback
admission guard has compiled contract coverage but is not in measured476.
This is bounded route validation, not exhaustive CPU correctness proof.

`--firmware-sampler native` replaces the complete, code-qualified BIOS
GXInitTexObjLOD operation with Aurora-derived native computation. Input spans,
aliasing and full operation budget are checked before architectural writes;
object and stack outputs retain memory preparation/publication. Unsupported
inputs retain original native replay/AOT execution, never CPU interpretation.
Build choice `reference` retains that original implementation. Oracle486 covers
55 sampler cases including clamps, fractional values, filters, flags, initial
reserved bits and short-deadline rejection against original AOT CPU361. All
architectural state, full RAM, FIFO and cycles match those fixtures. Real Card484
also matches three actual framebuffers with zero interpreter/misses, but does
not establish a performance benefit; `reference` remains the default.

The native FIFO entry excludes CPU writers. Compatible indexed/direct triangle
primitives may share a native vertex/index batch and union their actual input
array spans. Effective native state changes, copies, PE notifications, bounded
index rollover and return to the machine retire the batch. Matrix/format,
topology, resource lifetime and guest-visible effects remain meaningful.
Array/texture reuse requires the actual writer generation or an exact-byte
comparison when tracking is unavailable. Guest observers still materialize
owned bytes. Wrapped scissor/viewport mapping and staging segmentation retain
required pixels and every nonempty primitive; they do not alter guest clocks.

The direct renderer now uses shared GPU copy kernels for tiled texture copies
and the live machine ownership manager for native texture views. Pointer
resolution alone does not observe bytes; incompatible views materialize before
decoding. Actual GPU502 covers RGB565/RGBA8, I4/I8, Z16/IA8, CPU overwrite without
rebinding, overlap/eviction, stride padding and terminal errors. RGB8's absent
destination alpha is modeled without replacing fragment alpha used by blending.
Shader precision/other pixel-format corner cases remain outside this bounded
check. Actual title compatibility is pending. Earlier direct445 loses
Card446; incomplete shader/palette rendering invalidates the earlier apparent
full-speed results. Default466 fixes cold native shader draw loss and repeated
TLUT transfers. Focused GPU467 passes; real Card468 measures60.63/62.77 VIHz
versus packet46145.81/46.26. The captured text and Link icon are present. Broad
visual/audio checks passed with owner feedback "Looks and sounds right" and
"This is flawless." Endurance, headroom, persistence
and current mixed/LLE substitution acceptance remain open. CPU/DSP interpreter
and native-miss counters are zero on this short route; DSP uses native HLE.

Experimental `--firmware-timing bounded` owns supported semantic BIOS operations
up to32768cycles across interior CPU/device events. It must start before a due
event, charges the entire maintained operation cost, and returns to device
service after completion. It never clamps/refunds executed cycles, increases
guest clocks or disables audio work. This is an HLE timing approximation;
`strict` retains full-window admission and original AOT remains the floor.
Bounded builds currently require the host SDK provider. Native GX instruction
replay retains its stricter per-block admission independently.

The bounded provider owns one text-layout plan only between its admission and
return. Supported live code and inputs are checked before planning; no cache
survives a call or assumes guest RAM remains unchanged. Output-only ranges do
not require their old bytes as inputs. Actual writes still prepare ownership,
journal, invalidate overlapping reservations and publish required ranges before
return. Layout widths publish as one contiguous batch, followed by the line
counter in original order. Declined calls discard the plan without stores.
Short real-Card tests and focused fixtures pass; complete timing/order, menu,
mixed-build, audio and persistence qualification remains open. No default change.

Experimental BIOS `module-native` selects the complete SDK/GX service group
inside the fixed CPU/MEM1 AOT module. Its optional firmware-services ABI1 export
binds board preparation/commit/FIFO callbacks and reports actual service failure
and call counts. The host requires this export for that build choice. Internal
SDK pointers name the separate module MEM1 object; its outside observation,
mutation, journal/reservation, timing/admission and FIFO contracts remain in
force. The existing host SDK/native-GX providers and original native bodies
remain buildable substitutions. Optional Windows/Clang ThinLTO changes compiler
optimization only; other hosts retain the same C provider without that option.
This selection is not yet runtime/performance/correctness qualified.

Experimental `--firmware-gx-group closures` widens three BIOS native operations
to include verified helper bodies and compiler-outlined loops. One owner holds
register locals, staged RAM and FIFO bytes through those internal calls. Every
block still observes its earned CPU/device deadline; unsupported code, inputs,
IO or short timing windows decline without speculative effects. Live main and
helper bytes are checked; no immutable-code assumption was added. The separate
`entries` provider and original AOT bodies remain available at build time.
Captured-input comparison is exact for14 exercised inputs. Real Card417 loses
performance and subset418 is mixed, so neither is promoted. Pacing, mixed-build
endurance and broader correctness remain unqualified.

## Build and title identity

`player` is the normal engine profile; `lle` selects the deliberate accuracy
floor. Titles use the engine entry and select quick or optimized release quality.
Stop-on-miss is the separately named `qa-stop-on-miss` build selection. The native adapter checks the exact BlueWake commit, and
the donor builder checks RecompCore/DolRecomp pins and its generated-source
digest. Local receipts record firmware/disc identity and the actual route.
An alternate donor can implement the same observable service contract without
sharing a CPU struct, scheduler, private memory representation or device graph.

For a new title: provide disc ID/revision, verified executable/module hashes,
relocation/binding information and reproducible routes in a title profile.
Shared bodies must not embed a game's guessed addresses. A recognized SDK
name is not proof of a compatible ABI or complete behavior.

Function-native profiles can declare a disc filename namespace in
`build.rel_prefix` (one identifier and a trailing dot). Only that prefix
is stripped from direct REL basenames. Build paths still require simple
names. The DTK overlay applies the same mapping before checking each hash.

For a title whose startup loads an additional module before user input,
`build.boot_rel` identifies the DTK basename (`object`), build basename
(`name`), numeric module `id`, original `sha1` and SDK link `entry`.
This supports a MEM1 module passed in r3 with terminal relocation streams.
The developer build runs the game's own disc boot hidden and muted to
observe that input before the SDK relocates it. It checks the original
hash before importing that module's symbols or splits. The temporary
producer has no gameplay role. The final executable contains the checked
module's native functions and uses the ordinary live link/unlink tracker.
No RAM snapshot or captured load address is a startup input.

## Firmware and devices

Disc-only builds start with the mounted disc, a working drive, clock and
console settings, and run the original disc apploader through the game
handoff. They keep the shared memory cards and serial devices. The boot
provider is recorded in the build and replay identities. Original firmware
checks below apply to the IPL provider.

The firmware floor must execute real reset, BS1, BS2 and device-visible boot
operations. Disc insertion/detection and the apploader transition are separate
checks. Native direct-title initialization is allowed, but cannot close those
checks. Missing/unsupported device work must report failure honestly.

At replacement boundaries validate needed arguments/registers, guest-buffer
layout/ownership, returned results/errors, caller continuation, callbacks,
ordering, lifecycle, persistence and required timing. Internal instructions,
scratch registers and unobserved device steps may differ in HLE. A whole
replacement can own the consumers of formerly shared internal state.

## Graphics and audio

The native machine observes the VI framebuffer at the start of active video,
after the guest-programmed equalization and pre-blanking interval. Retrace
interrupts and their handlers may update the framebuffer during that interval.
Field pacing, input sampling and audio service retain the field-boundary clock,
and so does guest-visible GX service: copy publication, PE finish/token
interrupts, the blocking renderer's drain and the pixel-aspect guest write run
at the retrace boundary; presentation repeats the service before sampling.

Frame costs name three copy counts. `display_copies` counts display copies
completed between two retrace boundaries; 0 followed by 2 is phase drift, not a
lost frame. `timeline.scanout_display_copies` counts copies between two
active-video scanouts. `timeline.dropped_display_copies` and the `dropped_frame`
hitch event (enum `GCN_HITCH_HELD_FIELD`) record the defect itself: a display
copy completed into a framebuffer the VI scans and entirely overwritten before
any scanout covered it. A title that shows each image for two fields records
none, and neither does a frame assembled from overlapping strip copies (the IPL
copies rows 0-225, then the next strip from row 224).

Frame-cost buckets are exclusive host phases that sum to the field's wall
time. Each sample's `split` shows the six sub-phases separately.
`guest_ns` counts CPU work. Timed transactions are serviced by the device
scheduler, so `device_ns` = `split.device_ns` + `link_ns` (SI/Joy Bus)
+ `link_advance_ns` (handheld catch-up inside a transaction).
`present_ns` = `present_aurora_ns`
+ `field_service_ns` (retrace GX service, host status, pads) +
`handheld_advance_ns` + `handheld_draw_ns` (submission and backpressure) + `handheld_audio_ns`. Each sample's `stage` holds
per-field deltas of always-on counters (zero values omitted): Joy Bus
transfers, failures and NOREP latch/read/clear per port; handheld
`run_until` calls, slices, scheduler passes, cycles, yields by kind
(returned, deadline, unsafe instruction, reference instruction, IRQ entry,
IRQ return, halt), frames produced, native frames and presents, GL frames,
bytes and draws; PowerPC native work cycles, services, generated services
and detected idle spins (cycles and host ns, a lower bound: two consecutive
services from one guest PC with identical register state and no other
service between); retail texture-cache hits, misses by reason (no
identity, new object, no handle, texture data version, TLUT object, TLUT
data version), palette conversions and their time, texture upload bytes;
texture copies by provider with their host sub-times; and every hitch span
summed per cause (`span_<cause>_ns`/`_count`, all threads, before the 1 ms
event threshold; nested spans overlap). Linked titles also write
`link-events.json` (contract in `gcnllr/recompcore_link_events.h`): a
bounded per-port Joy Bus record that keeps every failure, state transition
and NOREP event in full, the last successes before each failure, run
aggregates of the rest, and failure episodes that tell one missed response
from a sustained removal. Development builds serve it through the
`link_events` debug command.

The build-selected batched submission provider may publish an immutable GPU
resource handle before submitting its recording packet. It records each copy's
encoding after that copy's resolved snapshot and before reuse/clear can affect
the source. Actual CPU materialization, PE completion and VI scanout must submit
those earlier commands before observing them. Publication does not assert GPU
completion. The owner-thread composition avoids reentering a waiting FIFO worker;
the segmented provider keeps its original submitted-before-publication route.
Late encoding failures stop ordered retirement instead of exposing a successful
completion. `--gx-submission segmented|batched` is independent of whole/sliced
copy ownership; neither choice disables unrelated native/SDK optimizations.

`--gx-completion physical|owned` selects the separate PE completion provider.
Physical waits for actual host GPU execution. Owned requires composed observed
memory: it submits immutable generations, waits for host encoding/submission
acknowledgement and checks terminal encoding errors, then retires guest effects
in FIFO order without a host GPU execution fence. It must retain those resources
until their consumers finish. CPU/DMA/EFB/debug observations still obtain actual
bytes and wait; native VI consumes them in GPU queue order. No result may be
treated as current CPU RAM merely because PE completed. Unsupported/eager
transfers retain physical completion. Guest clocks and earned event ordering
remain in the machine; this choice does not increase clock rates or drop work.

Dense native display copies may retain only their surviving GPU-owned
intervals after partial replacement. The immutable source retains its original
geometry. Materialization must write only intervals returned by `next_span`,
including after a newer owner has retired to CPU RAM; old pixels must not
resurrect inside those holes. Native VI requires complete visible-row/image
coverage, otherwise it reconstructs exact RAM. The build-selected whole-copy
owner supplies the same observable memory, order and completion contract with
eager preservation work. Fixed fragment limits fall back to that behavior.

Graphics contracts include actual geometry/state, texture contents, resource
lifetime, EFB copies/readback, completions and framebuffer publication. No
skipped draws or captured-frame substitution. Exact reference regressions
and tolerant HLE visual comparison are different evidence.

Audio contracts include decoded content, queues/cursors, completion and
ordering, guest-visible progress and sustained delivery. A dummy host sink
can validate emulation silently; it does not prove audible quality. Owner
playtests use normal audio.

## Persistence

Preserve real SRAM and native game progress. Test destructive card operations
only on copies. Validate file structure/checksums, guest results and reload
after restart. Do not initialize a fresh successful result in place of a
failed read/write. Current-build load/rewind correctness matters; old snapshot
compatibility does not.

## Diagnostics and qualification

### Gameplay Diagnostics session recording

Every player links the session recorder (`src/recompcore/session_replay.*`,
shared `recomp-diagnostics-core` replay writer). With the launcher's Gameplay
Diagnostics toggle, `title_runtime.py` passes `--session-record <session>/replay`.
It is host-only observation: guest execution is identical with it on or off.

- One admission (`admit_pads`, `machine_session.inc`) carries every pad sample
  to SI: host pads at the VI field edge (tick `F`, the established sampling
  point), netplay seats and the development replay queue at the title pad-read
  entry (tick `P`), netplay seat setup (`S`). Records name the admission
  sequence, field index and guest cycles, never host time.
- `session.replay` is text: `GCNREPLAY 3`, header lines (`BUILD`, `ROM`,
  `BIOS`, `MODS`, `RECORDS`, `STATE`, `NETPLAY`, `TICK`, `EFB_SCALE`,
  `PIXEL_ASPECT_ADDRESS`, `DISPLAY`, `HOST`, `GPU`, `RPROFILE`, `SRAM`, `RTC`, `CARDA`,
  `CARDB`, `RSTART`, `DIGEST`), then records: `S` card image and renderer
  start-set blobs (zlib, in `session.replay.state`), `I` four-port input on
  change, `K` keyboard/mouse reads on change, `V` host output view on change,
  `H` per-field digest (CPU, devices, rotating 512 KiB MEM1/ARAM slices; all
  memory about once per second). The CPU and device parts digest an explicit
  list of architectural state serialized little-endian (`STATE gcn-arch-1`,
  `machine_session.inc`): registers, FPR/PS, SPRs, reservation, locked-cache
  tags and a rotating 16 KiB locked-cache slice, function-native register
  banks; PI, interrupt lines, decrementer, VI registers and beam, DI, drive,
  SI. Host padding, pointers and bookkeeping never reach it. Format 2
  recordings hashed host structs and are refused with a message; `T`
  slow-field host timeline (never verified), `R` renderer path switch, `E`
  end, `X <field> <cap|writer|intervention> <reason>` early stop. `disc.sha256`
  is written beside it (pending name, then renamed) by a background-priority
  thread; a malformed one is a corrupt recording.
- Renderer path. A retail draw whose material the specialized builder can
  create uses its specialized pipeline once compiled and the general fallback
  while it compiles; that choice depends on host compile progress, and
  texture-copy bytes the guest reads back from GPU-resident copies follow from
  it (a Melee replay against a cache with 195 more recipes diverged in MEM1 at
  field 5351 while CPU and devices matched). The session owns the choice
  through the core's hook (`gcnllr/native_render_path.h`,
  `gcnllr_native_gx_set_render_path`; the session's `decide` and `drawn`).
  The renderer reports every retail draw that reaches pipeline selection,
  decide first, then drawn with the requested and actual path. `RSTART <n>
  <xxh3>` stores the pipelines usable when recording began, and `R <draw>
  <pipeline> <field>` the first specialized use of every other pipeline.
  `<draw>` counts, from 1, every decide call in FIFO stream order; the stream
  is a pure function of guest execution and each draw reaches selection once,
  independent of host capabilities, so the ordinal is the same in every run
  whatever the translation thread's timing. `<field>` is informational. A
  recording never changes the live choice (decide returns readiness). A replay
  draws the general path until the recorded draw, switches there (waiting for
  the compile when needed) and never specializes a pipeline the recording did
  not; a different pipeline, or a draw without a choice, at a recorded switch
  is a `render-path` divergence. `D <draw> <pipeline> <requested> <drawn>
  <refusal> <host_refusal> <field>` records a draw whose actual path differed
  from the requested one (the general path refused it, e.g. capacity); a
  replay must repeat every `D` exactly and add none. `RPROFILE` (capability
  bits, MSAA samples, internal scale, anisotropy, depth format, ubershader,
  render path mode, backend) is required: strict playback refuses another,
  inputs-only warns; vendor/device stay in the `GPU` warning. The hook is
  installed after graphics start, the header and the start set, before the
  first guest draw, and cleared before the session closes; a renderer that
  refuses it stops the recording (`X ... renderer`) or refuses the replay.
  Replays use a new, empty `render-cache` directory beside their reports (the
  title's recipe seed is copied in as a compile speed-up only) and never open
  the player's cache; correctness does not depend on cache contents.
  `RSTART none <reason>` marks builds without the choice (software renderer,
  all-blocking renderers); `renderer-ungated` (non-retail GXCore draw modes)
  warns on replay.
- Every other renderer decision is a function of the guest command stream:
  general-variant pipelines and the startup general pipeline are created
  blocking; general-only materials never request a specialized pipeline and
  the general path draws or deterministically skips them; copy-cache verified
  hits compare guest bytes; GPU-owned copy versus readback follows copy formats
  and the guest reads that materialize them; no texture replacement is
  registered; frame interpolation and post effects are presentation only.
- The background writer flushes about every 100 ms. A full queue or the
  256 MiB per-session cap stops recording with one message (`X ... cap`
  names a renderer path row that reached it); the game thread never waits on
  it. Playback reports a cap or writer stop, or a missing end record, as a
  truncated recording that verified completely. At exit the machine runs its
  final scheduler barrier and drains graphics before the session closes; E,
  writer end and shutdown happen under the emit lock and later rows are
  dropped silently.
- `--session-replay DIR` checks the header line by line (a GPU/driver
  difference only warns; an identity either side could not compute is
  `unavailable` and never matches, so strict playback refuses it), mounts the recorded cards/SRAM/RTC as volatile media
  with no persistence path, injects the recorded input at the same admission,
  verifies every `H` and stops at the end (exit 0). A truncated tail (an
  unterminated final line at the end of the file) is replayed through its
  last complete record; a line longer than any record before the end is a
  corrupt recording (exit 2). Every reader uses the same line rule. The first mismatch prints
  `FIRST DIVERGENCE field=N part=<name>`, writes `replay-divergence.json`
  (parts plus 1 MiB MEM1/ARAM block hashes) and exits 2.
  `replay-result.json` names the outcome and its exit status
  (`verdict_exit_code`): `complete` 0
  (through the recording's end, its own early stop or the until-field),
  `refused` 2 (identity, format, disc), `corrupt` 2 (a damaged record),
  `diverged` 2, `replayed-with-divergence` 3 (inputs-only), `incomplete` 4
  (the replay stopped first: window closed or a development intervention);
  a runtime failure keeps 1. `title.py replay` returns 5 when it cannot
  start and 1 when the runtime wrote no result.
  `--replay-until-field N`, `--replay-paced-from-field N` (unpaced and silent
  before N) and `--replay-verify-full` (full MEM1+ARAM per field) apply.
- Netplay input is recorded through the same admission; the former
  `GCNRPL01` netplay input file and `--netplay-record-input`/
  `--netplay-play-input` are retired (`--session-replay` with the match's
  `--netplay` seats replays a match). Rollback matches are not recorded.
- Development interventions without a guest position (debugger pad override
  outside a replay tick, guest RAM write, disc change, checkpoint load) still
  take effect; they stop the recording, or end a replay (incomplete, exit 4),
  with one message.
- For offline, function-native desktop review with synchronous retail GX,
  use `prepare.save_state` with an absolute `path` and a lowercase file
  `sha256`. Play and Restart start a fresh process, restore the game before
  disc boot, present the saved scanout and pause. No input recording is
  required. A missing file, changed content or mismatched build fails closed.
  These local development files contain game memory and private progress.
  Keep them outside source control and player packages.
- To prepare a scene once, set `prepare.save_state` to
  `{"prepare_from_card":true,"path":"<absolute card image>"}` in the
  preparation session. It copies slot A into volatile memory. Pause outside
  draw scopes and use the development `save_state` command with a file path.
  The file contains guest registers and memory, GX register and framebuffer
  state, audio and private card state. Use the same build and disc. Internal
  resolution and widescreen may change between capture and Play. The renderer
  maps the saved color and depth together onto the selected raster grid before
  the next draw. Live stack replacement and linked sessions are unsupported.
- A separate offline replay tool may set the gameplay case's
  `prepare.replay_checkpoint` to `{"directory":"<absolute replay folder>","field":4200}`.
  Keep session.replay, session.replay.state and disc.sha256 together outside
  the profile's rotation pool. Play reconstructs the scene from the recorded
  console media and inputs, silently and without pacing, using strict replay.
  At the verified field the renderer returns to live policy and the panel
  pauses with the controller available. Restart reconstructs the same field.
  An incompatible build, missing field or divergence fails the launch.
  This takes time proportional to the recorded prefix. No GPU snapshot is
  loaded. The session uses volatile cards and SRAM throughout. Use a regular
  launch for checks of persistent saves or launcher behavior.
- `GCNLLR_TEST_INPUT_SCRIPT` (test only) replaces the host controller source
  with a scripted per-field input file for automated hidden runs.
- `title.py replay --session <play session> --work-root W --profile P
  [--until-field N] [--paced-from-field N] [--verify-full] [--hidden] [--mute]
  [--unpaced] [--empty-render-cache]` stages exactly as Play (verified closure,
  original IPL and disc, the recorded view settings) into a new profile that
  must lie outside the recording player's, writes
  `P/sessions/replay-<id>/` (`run.log`, `hitches.json`, `frame-costs.json`,
  `replay-result.json`, `replay-divergence.json`) and returns the runtime's
  exit code.
  `title.py play --no-recipe-seed` starts without the title's recipe seed
  (with a new profile, an empty renderer cache) for cold-cache checks.
- Retention: each Play keeps the recorder's files (`session.replay`,
  `session.replay.state`, `disc.sha256`) of the newest 20 earlier Play
  sessions while they total at most 2 GiB, whichever limit is reached first,
  and deletes only those files of older sessions. Logs, hitch records and
  saves are kept. Replay sessions (`replay-*`) are a separate pool with the
  same limits, applied by Play and by each replay: older ones lose their
  `render-cache[-n]` directories and `replay-full.log`; reports and logs are
  kept. Links are never followed. A replay writes its reports to
  `GCNLLR_SESSION_DIRECTORY`, or else to a new `replay-<id>` beside the
  recording's session, never the working directory.

The existing newline-delimited localhost TCP interface is compiled and linked
only when `GCNLLR_DEVELOPMENT=ON`. It starts only for an explicit nonzero control
port. Ordinary players and owner reviews without development enabled contain
no listener; QA selection and review packaging alone do not enable it. Reviews
that need controls use optimized development builds and are never publishable.
Release packaging rejects development builds and listener-bearing executables. The accuracy floor uses `{"id":1,"cmd":"ping"}`.
Useful floor commands include `get_registers`, `read_ram`, `screenshot`,
`set_input`, `execution_state`, `rtc_state`, `audio_state`, `present_state`, `xfb_pub_count`,
`mmio_dump`, `event_dump`, `pc_seen`, `checkpoint_arm`, `checkpoint_resume`,
`insert_disc`, `eject_disc`, `quit`. See imported debug source for parameter
details; screenshots are actual decoded guest XFBs.
`execution_state` exposes retired interpreter instructions and unique native
misses. Every player links a counted instruction interpreter: a native coverage
miss continues through it. Nonzero fallback is reported honestly and does not
fail a player build. Only the named coverage-QA selection stops on a miss. `audio_state` separates optional silent capture counters from actual
speaker-device counters. A valid nonzero PCM capture is delivery evidence,
not a fidelity or audible-quality claim.

Compiled `services` identities expose graphics, firmware and clock providers
independently. The DSP backend has separate native/interpreter/miss counters.
DSP HLE identifies its supported native ucode implementation; AOT reports its
native and counted interpreter work separately. Player AOT retains fallback;
strict coverage is an explicit QA selection, not a player acceptance gate. Build
receipts and session hashes identify the actual binary; a configuration request
alone is not execution evidence. See [GameCube Menu service history](https://github.com/mstan/gamecube-menu-recomp/blob/main/docs/BIOS-SERVICES.md).

`input_schedule` queues complete controller states at future VI field edges;
`input_schedule_state` reports field/pending/applied counts. `checkpoint_field`
parks at a native dispatch boundary after the requested field and can atomically
resume a prior checkpoint. Paired runs must use matching field/input records
and advancing CPU/XFB evidence. These diagnostic parks perturb host timing.

`rel_state` reports catalog size, bindings, calls and rejected identities.
`dsp_debug` reports non-consuming DSP architectural state and a bounded DRAM
word range (`addr`, `count` up to 256). It drains outstanding DSP execution
before copying state and never acknowledges mail, pops stacks or restores a
snapshot. It is diagnostic observation, not an audio-progress shortcut.
Native REL eligibility comes from the live OSModuleInfo list and masked
disc-derived instruction checks. It does not install module bytes or recreate
loader state. A relocated immediate is an operand of a fixed native body;
changing an opcode or register selector invalidates eligibility.
Native REL operands may be prepared in separate host tables after full live
section verification. The tables contain actual retail-linked operand words,
not new host instructions. Invalidation, rebinding and current-build state load
force verification/preparation again. Preparation failure must reject native
dispatch; a new module cannot execute its table-based REL bodies without a
functioning preparation hook. Runtime loading remains the retail loader's job.

`machine-native` uses `include/gcnllr/native_gx.h` at the machine's FIFO
boundary. MEM1 belongs to the machine. Service callbacks materialize actual
GPU copies before ordered PE effects; copied tile rows preserve guest stride
padding. Window input feeds the existing SI device. Current native GX debug
snapshots are rejected because GPU resources are not serialized; native game
memory cards continue through the machine's separate persistence device.
The ABI includes a machine-thread effect service and permits cooperating
FIFO translation. The ordinary cooperative provider polls nonblockingly;
the streamed group joins submitted work at an earned device boundary so host
latency cannot burn extra guest cycles. PE finish/token notifications and completed GPU-to-MEM1
writes execute on the machine thread, in command order. A worker waits for
memory publication before reporting the corresponding completion. Ordered
drains, peeks and shutdown wait while servicing these effects;
the frontend and Aurora recording state have one owner at a time.
ABI 6 identifies a completed-scanout capability and reports verified copy-cache
hits/invalidations. The default VI policy remains a full observation barrier.
The experimental build-time cooperative policy submits bytes and services
completed effects, then presents the actual selected MEM1 XFB under recording
ownership without draining unrelated queued work. A translator releases
recording ownership before awaiting a machine-thread effect, reacquiring it
on success or failure. Status snapshots use the same ownership. No queue wait
may hold that lock on the machine thread. This is not a live provider toggle.
The optional MEM1 write-epoch callback is restricted to synchronous translation:
CPU/DMA writers cannot run concurrently with its queries. A successful query must cover every writer,
including raw native stores and aliases; unavailable tracking requires hashing
the actual bytes. A cache entry without a known unchanged epoch cannot retain
an EFB shadow over modified MEM1. Reference builds retain portable allocation
and content hashing rather than requiring the Windows optimization. Threaded
translation uses content hashing and the guest's resource/DrawDone ordering;
the stopped-writer epoch provider cannot be selected with this configuration.
After a packed texture copy is materialized, its GPU image can instead be
validated against a hash of the actual encoded copy bytes. Reuse compares the
sampled layout and actual MEM1 contents; CPU overwrites, incompatible views and
unknown/strided layouts must take the real-memory path. The expected hash comes
from produced copy bytes, never a later RAM snapshot that might already include
a resumed CPU store. The eager provider materializes these copies in order.

ABI 7 additionally permits build-selected immutable display-copy ownership.
The machine publishes each generation's active rows before corresponding PE
completion and owns the token until explicit retirement. RAM can remain
unmaterialized only while every observer participates: generated CPU loads
and stores, SDK pointer kernels, device DMA, audio, code verification, debug
reads and captures. A consumer must see exact encoded bytes, preserve stride
padding and partial-write neighbors, and propagate a failed readback as a
terminal failure. Presentation can use a retained generation only when the
machine-selected VI address and complete layout match it. Other layouts use
ordered actual MEM1; generations may not be identified by address alone.
The eager build remains available through `--gx-copies eager`; resident is a
build option, not a live switch. Renderer/core fixtures pass; integrated
resident gameplay and performance qualification remain pending.

The GPU-owned display build selects a retained color source for VI. The
machine publishes ownership of the active XFB rows before the corresponding
PE effect. The complete matching VI layout consumes that generation through
the GPU packet queue. The display applies the copy filter and scale to the
retained source. A CPU, DMA or debug observer requests the canonical YUY2
bytes through the same owner, using that immutable source and its captured
filter state. The eager reference publishes those bytes before completion.
The display-only group (`--gx-copies gpu-owned-display`) keeps texture copies
eager. The `--gx-copies gpu-owned` build also retains immutable EFB texture
copies at the render resolution. Matching consumers bind that image directly.
Dense I4 and IA8 views use their tiled byte layout to sample the retained
source in a GPU pass before the draw. CPU and device reads and overwrites
continue through the memory owner. Strided or unsupported view layouts use
ordered guest bytes.

`gpu-owned` is the Aurora default on every build path (function-, firmware-
and block-native, and direct `recompcore_build.py` use); `tools/common.py`
`resolve_gx_copies` is the single resolution. `auto` resolves to `eager` when
another selection of the same build requires eager copies: software graphics,
`--direct-display-copy`, `--game-state` checkpoints and eager block-native CPU
memory. An explicit copy mode is never replaced; a conflicting one fails the
build. `eager`, `resident`, `streamed`, `composed` and `gpu-owned-display`
remain explicit selections. The host receipt records the effective mode
(`gpu_copies`) and `gx_copies_source` (`default` or `selected`); the title
receipt records `selections.resolved.gx_copies` with its origin (`default`,
`declared` or `override`). Copy ownership is not netplay data: peers already
agree on the exact executable, which carries this build-time choice.

`--gx-frame-packets` keeps the display and texture resolves in the same
recording as their consumers. An actual CPU or device byte observation can
submit that work before the next VI frame. With `--gx-one-copy`, the gather
pipe writes directly into host-owned command storage and the parser borrows
its spans. The CP producer and consumer advance together until an enabled
breakpoint. Bytes written during a stopped or unlinked FIFO follow the
ordinary RAM path. A real read or partial write of a retained FIFO address
observes the corresponding 32-byte burst through the same memory owner.

Owner-only byte flags live in the native module, separately from fixed CPU
and MEM1 objects. The executable binds to that same array and installs its
callback separately in both runtime images. A concurrent GPU resolver uses a
manager-owned atomic page query and requests owner preparation only on a hit.
It never waits for its own FIFO worker; materialization does not drain FIFO.
SDK readiness and pointer resolution remain pure. Pending SDK ranges decline
to guarded native guest bodies before any parallel kernel is launched.
Bounded eviction, overlapping publication, CPU partial writes and shutdown
preserve pending bytes; failed materialization cannot clear ownership flags.

ABI9 adds exact-token completion for ordered streamed readbacks. An already
observed, overwritten or superseded token is a successful no-op; its retirement
must not force or clear a newer overlapping generation. A live token must
publish its actual active rows before PE, preserving padding and propagating
failure. Owner-thread FIFO translation is a build choice; the GPU render
worker remains active. Neither implementation changes guest clocks or skips
draw/simulation work.

Prepared firmware blocks are another build-time choice, separate from device
selection. Prepaid copies retain original instruction effects and every guest
PC store; a deadline refund resumes the original next instruction with precise
charging. Unknown prepaid-state transitions stay on their original bodies.
Parent source provenance and all derived bytes are verified before reuse;
preparation never changes original source or runtime boot initialization.
This is static/AOT source specialization, not runtime interpretation or JIT.
The original static bodies remain the reference choice.

The native donor retains its own input scripts, player probes, audio capture,
retrace limits and framebuffer captures. An adapter need not impersonate the
reference debug wire format to validate the same behavior.

Record passed, failed and unverified checks. Screenshots plus advancing guest
execution/framebuffer publications establish visible progress. Also inspect
input response, transitions, persistent saves and repeated route completion.
Count game frames, guest speed, presents, frame-time tails, audio underruns
and fallback execution separately. Wind Waker's baseline is 30 Hz game logic;
interpolation does not establish native simulation throughput.

The experimental `native-memory` service stack keeps a single machine-thread
publisher for dirty/write generations; concurrent readers still use atomic
acquire loads. CPU/cache flushes, synchronous DSP and marshalled GPU effects
are the publishers. Concurrent FIFO translation is rejected at build time.
The original multi-writer atomic publisher remains a separate build choice.
Generation values are freshness identities, not guest-visible counters.

With `firmware-access=spans`, admitted native BIOS services may coalesce
notifications for adjacent/overlapping writes, without inventing written
holes. Every actual store still prepares ownership first, journals old bytes
and clears overlapping reservations. Commit publishes native-code invalidation
and dirty ranges before FIFO output, external bus writes and guest return.
No guest execution or foreign-thread access to those bytes may intervene in
that native service. Preparation/commit failure is terminal; earlier real
stores are published and never replayed through fallback. Outside an admitted
service, writes retain immediate publication. `checked` retains the original
per-write path. These choices do not alter guest clocks or drop guest work.

For broad future content audits, derive routes from actual stage/room tables,
use systematic positioning cheats, and retain per-location evidence. Position
cheats may not set success flags for the transition or mechanic under test.

## Native REL catalogue lifetime

`gcn_native_rel_create` copies the catalogue descriptor, so its caller may
retire a temporary descriptor immediately after creation. The section table
and its code words and masks remain caller-owned and must outlive the tracker.
Both checked lookup and the observed native view use the owned descriptor.
Function-native machine initialization retains its allocated section table
until the REL tracker is destroyed.

### Native UI drawing scopes

`gcnllr/native_ui_view.h` provides balanced drawing scopes for proportional UI
at an adaptive display pixel aspect. Anchors use full-EFB coordinates; raster
clipping follows the same transform. End every scope in reverse order, including
early returns. Native fallback discards the abandoned scopes and restores the
full view. Titles supply layout data and hook bodies; the renderer owns mapping.

A title can bind named functions in a verified relocatable module with
`rel_hooks(rel, title, canonical)`. Return `None` for unrelated modules.
The `hooks` dictionary maps function names to entry/exit bodies or to a
callable that returns the entry, exit and transformed body. The optional
`preamble` applies only to modified translation units. The generator
requires unique function symbols in code sections. Use the live guest
address for module data because a relink can move the section table.

For a complete fixed-aspect screen, call `dr_native_ui_view_fit` before the
display copy with the fraction of the output width to occupy. The retained
host image is centered with solid margins. The hint expires at the copy.
Guest texture copies, positions and clipping remain unchanged.

## Desktop review

Run an optimized development build from recomp-qa-panel with a nonzero
`--port` and `endpoint: review` for offline cases. Pass the launcher
`--profile {profile_dir}` and supply a separate `seed_dir` for review saves.
The panel discovers the endpoint after Play and resumes the game unless
Pause on Start is selected. Restart relaunches through Play. Check linked
handheld windows separately from the console capture.

## Linked Game Boy Advance clients

For cartridge links with two disc downloads, declare the second file and
its SHA-256 under `build.gba_link.gcmb.secondary` using `file` and `sha256`.
Set `gcmb.console_code` to the first four bytes of the disc ID. Both files
use the same aligned LZ10 offset. The expanded hashes are `gcmb.sha256` and
`gcmb.alternate_sha256`. Their expanded lengths must differ so the receiver
can identify the requested program from its transferred LZ10 header.
Compile both programs and let the game choose on each download. Cartridge
entries supply the save geometry and omit `client_offset` in this mode.

A title can declare `build.gba_link` to attach one to four independent
Joy Bus devices starting at port 1. Omit the section for ordinary pad
titles. Only linked builds fetch the GBArecomp revision pinned in
`cmake/GbaLink.cmake`. Developers may supply a recursive checkout through
`GCNLLR_GBA_ROOT`. The engine refuses a handheld library whose
`gba_host_abi_version()` differs from the `GBA_HOST_ABI_VERSION` it was
built against, and every out-structure carries its caller's size.

The title supplies `ports`, the disc path `archive`, its `member`, the
client's `sha256`, and `entries` mapping EWRAM addresses to `arm` or
`thumb`. An optional `expand` object describes a BIOS LZ77 stream by
byte offset, EWRAM address and expanded SHA-256. Developer builds
compile the client into the handheld library. Play derives the matching
program from the selected disc and validates it before native dispatch.

For a standalone multiboot file use `file` instead of `archive` and
`member`. Set `reserved_word` when the title excludes the last four bytes
from its upload. The hash covers the uploaded bytes. A loader that moves
its tail before decompression may expand over that tail in the compiled
view. The actual transfer and relocation still use the original disc.

Set `accessory_port` to the last player number (also `ports`) for a local
optional GBA alongside GameCube pads. Earlier ports stay controllers.
The accessory defaults to None. A selected GBA answers probes, but its
window and audio only start after JoyBoot hands off to the client.
Closing this window unplugs the accessory for this session. The game
continues and the saved choice applies on the next launch.

For a cartridge that runs before the console connects, set `cartridge`
to `"e-reader"`. Count only the pads in `application.players`. Set
`accessory_port` and `ports` to the next physical socket. The cartridge
hash covers the uncompressed U.S. .gba. The developer sets
`GCNLLR_GBA_ROM` to that image or its single-ROM ZIP. The manifest's
`code_end` bounds executable discovery. Optional `thumb_callbacks` and
`iwram_arm_overlays` are half-open ROM address ranges for tagged callback
tables and relocated programs. The compiler emits guarded ARM templates
for the programs that share IWRAM. Play validates the player's cartridge
again and starts its native entry at 0x08000000. The cartridge handles
communication through the same timed Joy Bus registers.

A title can declare a mode-zero VPK0 program in `reader_download`.
The `file` and `sha256` identify a disc member with a little-endian
length prefix. `code_size` bounds the expanded instruction range at
0x02000000. `thumb_entries` are offsets from its ARM entry. The
developer build and Play derive the same instruction reference from
the disc. Only the cartridge is mapped as ROM. The reader still has
to receive or restore the actual program and expand it into RAM.
Compiled code reads live literal pools, including image-specific data
addresses. Backup filenames use the cartridge hash alone.

Player 2 selects the cartridge, physical input and ten GBA bindings.
Keyboard input follows handheld focus. A separate gamepad uses the linked
port's admitted samples. The Esc menu and Windows menu bar share a card
picker, five recent cards per profile and one-strip scan commands. With None
selected no image is required or attached. An enabled reader starts
its own display immediately. It accepts one card at a time via a raw
strip or a ZIP with matching numbered raw strips. The file decoder
returns bounded bytes in memory. Scan inserts one strip in the optical
sensor when enabled by the cartridge. F5 scans, F6 selects and F7 resets
the strip index. The handheld keyboard defaults to arrows, Z, X, Enter and
Backspace. Closing it disconnects until the next launch. A separate
profile flash file is keyed by the verified cartridge identity.

Linked titles may set `application.controller_types` to
`"gba-or-solo-pad"` to offer a local Player 1 Type selector. Omit it to
keep the usual input controls. The default uses linked handhelds. Choosing
a GameCube controller connects only port 1 and skips handheld startup
(`--solo-pad`). In GBA mode Play uses one bit per connected input
starting at bit 0 for port 1. An unused port stays disconnected even
between two occupied ports. Replays retain this initial assignment.
Local choices do not change the netplay topology.

The console owns time and input. SI latches each command on TSTART.
The handheld advances to the guest timestamps for request arrival,
reply completion and the field boundary. Independent Joy Bus clients
run to the earlier of the next device event and the console deadline.
Within that interval a client can skip complete laps of a Thumb RAM poll
after observing a read-only path return to the same registers and flags.
Every new interval discards that observation. Link commands, memory writes,
interrupts and device accesses stay on their normal paths.

On Windows one video thread owns all handheld windows and consumes
immutable snapshots in order. Other platforms retain main-thread video.
`gba_presenter_ns` measures completed presentation work and may overlap
simulation. Do not add it to the field's wall time. Port order
determines controller ownership. Windows and audio are host resources.
No separate GBA cable session is required. A linked checkpoint would
need all handheld execution states, transfer state and clock origins
alongside the console and renderer. The current function-native host
does not offer linked save states.
