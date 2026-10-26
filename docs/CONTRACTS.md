# Caller contracts and acceptance

## Build and title identity

`reference` and `windwaker-comparison` are fixed build profiles. CMake rejects
unknown profiles. The native adapter checks the exact BlueWake commit, and
the donor builder checks RecompCore/DolRecomp pins and its generated-source
digest. Local receipts record firmware/disc identity and the actual route.
An alternate donor can implement the same observable service contract without
sharing a CPU struct, scheduler, private memory representation or device graph.

For a new title: provide disc ID/revision, verified executable/module hashes,
relocation/binding information and reproducible routes in a title profile.
Shared bodies must not embed a game's guessed addresses. A recognized SDK
name is not proof of a compatible ABI or complete behavior.

## Firmware and devices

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

The reference uses newline-delimited JSON over localhost, port 4381 by default:
`{"id":1,"cmd":"ping"}`. `tools/gcnllr.py probe` validates success/error
responses. Useful commands: `get_registers`, `read_ram`, `screenshot`,
`set_input`, `execution_state`, `rtc_state`, `audio_state`, `present_state`, `xfb_pub_count`,
`mmio_dump`, `event_dump`, `pc_seen`, `checkpoint_arm`, `checkpoint_resume`,
`insert_disc`, `eject_disc`, `quit`. See imported debug source for parameter
details; screenshots are actual decoded guest XFBs.
`execution_state` exposes retired interpreter instructions and unique native
misses; static acceptance requires both to remain zero throughout the exercised
route. `audio_state` separates optional silent capture counters from actual
speaker-device counters. A valid nonzero PCM capture is delivery evidence,
not a fidelity or audible-quality claim.

Compiled `services` identities expose graphics, firmware and clock providers
independently. The DSP backend has separate native/interpreter/miss counters.
Native DSP acceptance requires a positive native count as well as zero
interpreter/miss counts and a complete successful shutdown journal. Build
receipts and session hashes identify the actual binary; a configuration request
alone is not execution evidence. See [BIOS-SERVICES.md](BIOS-SERVICES.md).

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
The ABI includes a nonblocking machine-thread effect service and permits cooperating
FIFO translation. PE finish/token notifications and completed GPU-to-MEM1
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

Owner-only byte flags live in the native module, separately from fixed CPU
and MEM1 objects. The executable binds to that same array and installs its
callback separately in both runtime images. A concurrent GPU resolver uses a
manager-owned atomic page query and requests owner preparation only on a hit.
It never waits for its own FIFO worker; materialization does not drain FIFO.
SDK readiness and pointer resolution remain pure. Pending SDK ranges decline
to guarded native guest bodies before any parallel kernel is launched.
Bounded eviction, overlapping publication, CPU partial writes and shutdown
preserve pending bytes; failed materialization cannot clear ownership flags.

The native donor retains its own input scripts, player probes, audio capture,
retrace limits and framebuffer captures. An adapter need not impersonate the
reference debug wire format to validate the same behavior.

Record passed, failed and unverified checks. Screenshots plus advancing guest
execution/framebuffer publications establish visible progress. Also inspect
input response, transitions, persistent saves and repeated route completion.
Count game frames, guest speed, presents, frame-time tails, audio underruns
and fallback execution separately. Wind Waker's baseline is 30 Hz game logic;
interpolation does not establish native simulation throughput.

For broad future content audits, derive routes from actual stage/room tables,
use systematic positioning cheats, and retain per-location evidence. Position
cheats may not set success flags for the transition or mechanic under test.
