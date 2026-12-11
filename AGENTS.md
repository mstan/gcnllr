# gcnllr

Work solo unless the owner authorizes delegation for the current task.

Read README.md, docs/ARCHITECTURE.md, docs/CONTRACTS.md and STATUS.md first.
The current owner HLE policy in docs/HLE.md applies verbatim. HLE/LLE choices
are build-time choices. A native implementation may own multiple LLE subsystems
or a whole runtime. Substantial upstream forks and API changes are authorized.
Keep a runnable LLE floor for the exercised contract; it need not be exhaustive,
fast, linked into HLE, or internally identical. No fabricated completion.
Player native CPU execution always links the counted interpreter fallback;
stop-on-miss is a separately named QA build. Ordinary player builds link no
localhost control transport or development histories. Bounded hitch events and
per-field costs remain enabled in player builds and are saved at exit. Only
GCNLLR_DEVELOPMENT=ON compiles and links TCP controls; QA selection and review
packaging do not enable them. An explicit nonzero port starts the development
listener. A control-driven owner review uses an optimized development build
and is never publishable. Release packaging rejects development builds and
executables containing the listener. Runtime mod writes to RAM and the loaded image remain
supported with their guards and invalidation.

Preserve imported licenses and attribution. New original code is MIT; this
does not relicense third_party. GPL-containing executables keep applicable GPL
terms. Never commit firmware, game data, generated guest code, user saves,
snapshots or Ghidra databases. Preserve native in-game saves. Cross-build
save-state compatibility is never required.

Use the central Beads database, F:/Software/beads/issues. System: beads-dvy;
gcnllr epic: beads-dvy.1; initial implementation: beads-dvy.1.1.

Use storage responsibly: check free space and I/O load before heavy work,
prefer an unsaturated F:/G: work root when practical, and track temporary data
for cleanup. C: is not used for task scratch, build outputs, caches or logs.
Preserve saves and ongoing evidence. Do not crawl project roots or drives.
Scope searches to this repository and narrow donor paths.

Owner checkpoint, 2026-10-24: commit/publish this framework privately and defer
the remaining BIOS timing/audio issue to a GitHub issue. Continue Wind Waker
in a fresh private windwakerrecomp title repository using this infrastructure
and the matching decompilation as annotations. Pristine BIOS endurance remains
an open gate; it no longer blocks title integration. Both LLE correctness
and HLE performance implementations must function behind interchangeable caller
contracts. Neither the prototype nor donor APIs impose preservation or backward
compatibility requirements. ModernGekko is replaceable and not prescribed.

Mute automated runs; owner handoffs use a normal window and normal audio.
Place the whole decorated owner window inside the monitor's usable work area,
including when the Windows taskbar is at the top. Never default its title bar
under the taskbar. Do not move or restart an active owner playtest to fix this.
Capture screenshots AND execution/framebuffer liveness before claiming visible
progress. Separate native game cadence from host presents and interpolation.
Record passed, failed and unverified behavior explicitly.

Owner checkpoint, 2026-10-28: BIOS passes the owner's visual/audio/control
validation. Preserve the accepted Aurora baseline and move on to Wind Waker.
Further BIOS-only tuning and broad qualification are deferred in
docs/DEFERRED-QUALIFICATION.md; do not make them prerequisites for game work.
Retain functioning build-time LLE alternatives and fix concrete regressions.

Keep the old repositories untouched. Do not publish upstream issues, messages,
pull requests or releases as part of this bootstrap without owner direction.
