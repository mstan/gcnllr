# Echoes online map-load disconnect

## Question for review

Can a temporary pause in one game permanently break both players' connections?
Review the failure sequence and return an implementation handoff to Codex.
Distinguish a local reproduction from proof of the cause in a particular WAN match.

## Evidence

The release uses Echoes 1043890, gcnllr a0a74d5 and recomp-net 1982ad0.
The lobby connects the launchers over ICE. Each launcher owns a pair of
anonymous pipes to its game. The library already has reader and writer
threads. Either 256-packet queue filling latches a terminal overflow.
Once the simulation stops pumping, its reader can exhaust the incoming
queue. Suspending the entire game can instead exhaust the launcher's
writer queue. Pressure also spikes when the reader catches up.

The released engine checks for a peer leaving explicitly and then for
15 seconds without incoming traffic. It can miss a local transport failure.
A bridge summary printed during teardown cannot establish when or why a
pipe failed. Closing a peer handle also causes an I/O error. Compare the
first errors on both sides, with source timestamps and session identity.

## Local results and implementation for review

Two hidden launchers used a local ICE route through the online lobby.
Each case started a fresh match. The initial thread was selected by
creation time, checked against game startup and CPU activity, and verified
by suspended replay progress. The five-second freezes affected the guest.

| Build | Simulation thread | Whole game process |
| --- | --- | --- |
| Released a0a74d5 | Both disconnected | Both disconnected |
| Relay c1a7908 | Recovered | Guest reported queue overflow with relay peaks of 33 in and 24 out, zero relay drops |
| Buffered adapter | Recovered, guest peak 23,436 inbound | Recovered, guest launcher peak 59,021 outbound |

The buffered build combines gcnllr 4498e6b, recomp-ui 7e0a1b5 and
recomp-net 121fe3a. The review build uses local source overrides for
both CMake trees. Final dependency pins await review and merge.
The shared library adds rnet_packet_pipe_open_buffered and
rnet_packet_pipe_stats. The existing workers own both queues. Each grows
from 256 up to 65,536 packets, retaining FIFO order and all message types.
Allocation failure and exhaustion remain explicit errors. Ordinary callers
keep the original limit. Both bridge ends opt in. The redundant relay and
its discard policy have been removed. Runtime stderr is unbuffered. The
bridge owns the active-match flag for its lifetime.

Both games advanced through 25 seconds after resume. The whole-process
case made little progress during the first 15 seconds. Its launcher queue
reached 90% of the ceiling. Review why the backlog continued to grow,
how repeated input bundles affect recovery, and how to bound memory and
catch-up latency without losing control messages or masking a dead peer.
The current maximum is about 75 MiB per direction per endpoint, retained
until close. This is a two-player result only.

The same build also reached startup agreement with the host reading a
network-share disc. The host accumulated 300 inbound messages before
the first simulation tick. A real WAN map transition, early manual Play
and a return to the waiting room remain open.

## Review criteria

* Evaluate gcnllr c1a7908 and recomp-ui 38ece31 separately. The relay
  moves datagrams into 8,192-entry queues and discards the oldest on
  overflow. It stops with the process. A 1 MiB Windows buffer is a byte
  budget, with no guarantee of five seconds of coverage.
* Prefer a bounded solution at the shared packet adapter if either end
  can still overflow. Preserve control messages, ordering, sender checks,
  real disconnects, malformed-frame rejection and loud transport errors.
  Keep the existing silence threshold. No wire format change.
* Log the first failure and peak backlog on both endpoints. Check runtime
  flushing before changing the Python forwarder, which already flushes.
* Keep connection readiness and active-match ownership separate from
  recovery. Check participating seats and fresh reports where available,
  inhibit duplicate waiting-room links and restore the lobby on exit or
  launch failure.

## Verification

Use separate hidden, muted launcher profiles and a fresh online room per
case. Verify local ICE routing through both bridges. Identify the initial
thread by creation time and the dispatch loop in machine.c. Check suspension,
resume in cleanup, and verify replay progress stops during suspension.
Freeze the guest simulation for five seconds, then use another match to
freeze the entire guest game for five seconds. Keep both launchers running.
Compare the exact release with each optimized candidate. Require sustained
progress on both sides beyond 15 seconds, without errors or disagreement.
Exclude deliberate teardown from failure evidence.

Check an early Play request, slow startup, return to lobby and a real
two-player WAN map transition. Preserve individual results. Hold releases
until the WAN check succeeds. Merge shared dependencies first, update
Echoes and Four Swords Adventures, then package from clean default branches.

## Fable handoff

State agreement or disagreement, the earliest supported failure, alternate
explanations, remaining risks and the smallest complete implementation.
Specify affected repositories, interfaces, shutdown handling and acceptance
checks. Return the implementation brief to Codex before release.
