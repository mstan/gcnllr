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

## Proposed changes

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
