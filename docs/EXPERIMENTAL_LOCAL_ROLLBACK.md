# GameCube engine: experimental local rollback

This is an experimental implementation for the shared
[recomp-net experiment](https://github.com/RetroPortingToolKit/recomp-net/pull/56).
The client candidate is `ae0f188d9979326a07d1aaf61851e1f044e06d14`
(wire 4, module ABI 1.4). The function-native snapshot mechanism has a bounded
real-game replay proof. The local-driver binding has a finite impaired LAN
gameplay check; full-match, online and performance qualification remain
incomplete. The existing delay path remains the comparison route.

## Native continuation component

`native_fiber.h` now exposes a same-process checkpoint owner for parked native
fiber stacks and their resumable contexts. Snapshots retain their stack
allocations and reject a different owner; caller-owned simulation/heap state
remains the engine's responsibility. The Windows x64 provider refuses an
unqualified CET shadow-stack profile rather than changing process protection.
The ordinary portable fiber path remains available. This is not a portable
execution-state file format.

The finite continuation contract passes Windows GCC and production clang-cl,
including stack/FP locals, reactivation after completion, branching history,
retained/discarded fibers and closing a source snapshot before resumption.
The function-native controller parks every guest continuation, including the
initial SDK thread, on an owned fiber before input admission. The snapshot
composition retains thread/REL metadata, CPU and memory/device state, HLE
audio, owned FIFO storage, GPU memory generations, the retail decoder, and
independent native/high-resolution EFB attachments. Restore rebuilds derived
dispatch/renderer caches and preserves retained snapshots across branches.
Audio writers retire before memory/resource capture; audio reconstruction
follows restoration of the target memory ownership map.

## Host boundary

`GCNLLR_GAME_STATE` supports the function-native retail/HLE profile through
same-process memory slots. It requires actual generated SDK HLE bindings and
rejects unsupported memory-guard/worker compositions. The shared
`function-matrix-v1` SDK provider binds five affine matrix leaves during normal
consumer generation; other guest functions remain AOT. SDK selection without
bindings is refused rather than mislabeled as HLE.

The first Windows two-controller Echoes Sidehopper Station check saved state,
advanced 30 native input ticks, restored and repeated the inputs. All 24 MiB of
guest RAM, observed registers, guest audio registers, cycles/fields and the
framebuffer matched exactly. A guarded timer RAM mod survived restoration.
Actual SDK HLE calls advanced; CPU native misses/unsupported instructions and
DSP interpreter/miss/failure counters remained zero. Captures showed the
two-player scene advancing. This does not establish full audio acceptance,
networked determinism or local-driver performance.

Single TCP-observed save/restore costs were 88.6/18.6 ms, including command and
quiescence overhead. Repeated in-runtime costs and replay headroom must select
the history/delay budget before online use. Native saves stay separate from
these disposable execution snapshots.

## Local input adapter

`--netplay-mode local` selects the shared incremental correction driver before
startup; `delay` selects the comparison path. Both use the same versioned,
explicit 32-byte row: connection state, buttons, both sticks, independent
triggers and mouse/keyboard controls. Reserved bytes are zero. Prediction holds
ordinary controls and clears relative aim and visor events. All occupied seats
are conservatively treated as consumed. Only confirmed corrected rows enter
the diagnostic input recording.

The initial adapter retains ten snapshots for an eight-tick history, preserves
guest GPU/DSP progress while suppressing repeated host presentation/speaker
output, and records capture/load/digest costs. A Windows HLE LAN check settled
both peers at 258 confirmed and verified ticks, including independent pad
inputs, with no reported fork. The HLE serializer needed a shared-provider fix
for uninitialized structure padding; the state hash was not filtered.

The parked-fiber provider also captures queued restored images before all
threads resume. That case has Windows GCC/clang-cl regression coverage. A real
180 ms one-way packet-delay run triggered a misprediction and eight replayed
ticks on each peer, then settled both at 241 confirmed and verified ticks with
no reported fork. This remains a finite prefix check, not full gameplay or
audio acceptance. Measured startup budgets, full launcher ICE handoff and
complete online/match qualification remain open.

A longer two-process HLE run with 180 ms one-way UDP ingress delay reaches
Sidehopper Station and settles both peers at 6,722 confirmed and verified
ticks. It performs 66 and 243 replay ticks respectively without a confirmed
fork; complete recorded inputs match. Actual captures show independent camera
motion, firing and Morph Ball. Rows retain distinct pad, trigger and mouse
values. This does not qualify all arenas, complete matches, peer-local window
cropping, audio judgment or the deployed online service.

Replay retains the same VI FIFO submission and ordered copy-service boundary
as live execution while suppressing host scanout. Volatile CPU register
mirrors are refreshed from the parked native ABI before snapshots/digests;
debugger polling must not determine their values. Full RAM, including XFB
bytes, remains in the confirmed digest.

Function-native snapshots share immutable 4 KiB MEM1/ARAM pages. Capture
compares every quiescent byte and copies changed pages, preserving direct CPU,
DMA, GPU, HLE and valid mod writers without depending on an incomplete dirty
map. Retained branches own their page references. A matched 241-tick impaired
pilot copied about 99.2% fewer RAM/ARAM bytes; it still compared all bytes.
Capture callbacks including retirement averaged about 7.1–7.2 ms and restores
19.7–20.4 ms in that contended pair. These are bounded pilot observations,
not a qualified game speed or replay-headroom result.

`--netplay-pipe READ_HANDLE WRITE_HANDLE PATH` selects the private Windows
packet transport explicitly. The runtime owns its session and local driver;
the launcher owns completed ICE agents and routing. A pipe failure cannot
silently select UDP. The engine advertises this capability and local rollback
in its build receipt. Complete launcher/Python/runtime handoff qualification
remains open; the component subprocess test alone does not establish it.

## Shared contract

Use the pinned submodule, not an independently updated sibling checkout.
Keep the full build/content identity and an experimental lobby namespace;
wire incompatibility alone is not a lobby announcement. Agree sync mode and a
common qualified CPU/backend profile once before frame 0. Local corrections
load a snapshot whose entire preceding input prefix is confirmed.

Canonicalize fixed-width inputs before publication and compare every byte.
Report non-consumption only after proving the guest and retained input buffers
did not observe that row. Suppress repeated presentation/audio during replay.
Budget delay/depth from built-host live, replay and rewind costs, not a console
name or a zero-duration coarse-clock sample.

The original retail image remains read-only. Valid guarded runtime image/RAM
and mod writes remain supported and belong in the snapshot/digest contract.
Preserve native saves; disposable save states need no cross-build compatibility.

The existing lobby/signaling/Coturn contracts support this topology. Client
TURN integration and deployed-service capacity still need qualification;
the retired gameplay UDP SFU is not a fallback.

Before promotion, qualify real HLE racer/shooter A/B workloads, individual
near-link regressions, complete match reports, cross-OS network matches,
minimum-hardware frame budget, long soaks and tester observations. Separate
Windows/Linux library tests do not establish those game-level results. See the
[RFC](https://github.com/RetroPortingToolKit/recomp-net/blob/experimental/local-rollback/docs/rfc-local-rollback.md).
