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

`machine-native` uses `include/gcnllr/native_gx.h` at the machine's FIFO
boundary. MEM1 belongs to the machine. Service callbacks materialize actual
GPU copies before ordered PE effects; copied tile rows preserve guest stride
padding. Window input feeds the existing SI device. Current native GX debug
snapshots are rejected because GPU resources are not serialized; native game
memory cards continue through the machine's separate persistence device.
ABI 3 adds an optional MEM1 write-epoch callback. CPU/DMA writers cannot run
concurrently with a service entry. A successful query must cover every writer,
including raw native stores and aliases; unavailable tracking requires hashing
the actual bytes. A cache entry without a known unchanged epoch cannot retain
an EFB shadow over modified MEM1. Reference builds retain portable allocation
and content hashing rather than requiring the Windows optimization.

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
