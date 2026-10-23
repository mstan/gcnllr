# gcnllr

Work solo unless the owner authorizes delegation for the current task.

Read README.md, docs/ARCHITECTURE.md, docs/CONTRACTS.md and STATUS.md first.
The current owner HLE policy in docs/HLE.md applies verbatim. HLE/LLE choices
are build-time choices. A native implementation may own multiple LLE subsystems
or a whole runtime. Substantial upstream forks and API changes are authorized.
Keep a runnable LLE floor for the exercised contract; it need not be exhaustive,
fast, linked into HLE, or internally identical. No fabricated completion.

Preserve imported licenses and attribution. New original code is MIT; this
does not relicense third_party. GPL-containing executables keep applicable GPL
terms. Never commit firmware, game data, generated guest code, user saves,
snapshots or Ghidra databases. Preserve native in-game saves. Cross-build
save-state compatibility is never required.

Use the central Beads database, F:/Software/beads/issues. System: beads-dvy;
gcnllr epic: beads-dvy.1; initial implementation: beads-dvy.1.1.

Keep bulk generated data off C:. Set TEMP/TMP and tool-specific caches before
running builds/tests/games. Use tools/gcnllr.py and an explicit work root on F:
or G:. Check free space and I/O load before heavy work. Do not crawl project
roots or drives. Scope searches to this repository and narrow donor paths.

Mute automated runs; owner handoffs use a normal window and normal audio.
Capture screenshots AND execution/framebuffer liveness before claiming visible
progress. Separate native game cadence from host presents and interpolation.
Record passed, failed and unverified behavior explicitly.

Keep the old repositories untouched. Do not publish upstream issues, messages,
pull requests or releases as part of this bootstrap without owner direction.
