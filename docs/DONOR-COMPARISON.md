# Cross-donor implementation comparison

This source audit accompanies the subsystem performance burndown. It is not a
claim that additional games have been built or benchmarked locally. The owner
authorizes substantial SA2B reuse, including PolyForm Noncommercial components;
retain their license and attribution when importing them.

## Frozen sources

| Project | Audited commit | Independent value |
|---|---|---|
| [SA2B Recompiled](https://github.com/sonsegajp/Sonic-Adventure-2-Battle-Recompiled/tree/5eddd260df8bd9684e3169c42c5d6daa9373e09a) | `5eddd260df8bd9684e3169c42c5d6daa9373e09a` | Own compiler, CPU ABI, REL loader, SDK scheduler and AX implementation; shares Aurora with BlueWake. |
| [lunchbox gcn-recomp](https://github.com/lunchbox-recomp/gcn-recomp/tree/9b0a2fee1c1b3e5625c70b2b10c20c2d9a959d48) | `9b0a2fee1c1b3e5625c70b2b10c20c2d9a959d48` | Shared title profiles, native execution/context bindings, OpenGL GX and microcode-specific DSP providers. |

Private audit evidence is `G:/Temp/Codex/gcnllr/diagnostics/donor-audit080`:
repository indexes, 27 narrowly selected files (under 0.4 MB total), exact
source URLs and SHA-256 hashes in `sources.json`. No game assets or generated
guest code are included. Existing BlueWake/RecompCore pins remain in the build
receipts and dependency locks; this audit does not silently update those pins.

## Findings and adoption boundaries

| System | Actual source finding | Consequence for gcnllr |
|---|---|---|
| Native calls/memory | SA2B emits direct function calls, uses a two-level indirect table and keeps module-side memory/REL-base globals separate from CPU state (`dispatch.cpp`, `ctx.h`, `emit.cpp`). | Compare hot generated code and bindings with our integration. Useful mechanisms do not require its direct-title startup. Measure actual compiled execution before claiming a gain. |
| REL lifetime | SA2B binds section bases after OSLink. Its OSUnlink path intentionally leaves callable entries until overwritten, citing post-unlink callbacks (`dispatch.cpp`). | Do not assume list membership alone defines executable-code lifetime. Investigate with real linked bytes/cache invalidation and a bounded lifetime contract before changing our verifier. This is an audit finding, not a validated change. |
| Scheduling | SA2B replaces the SDK scheduler with host threads and a single guest-CPU baton. gcn-recomp keeps the guest SDK scheduler and replaces save/load-context through native bindings (`sched.cpp`, `threads.cpp`). | Both are eligible HLE boundaries. Measure our scheduling cost before replacing it. Required guest memory/context, interrupt and ordering effects remain part of the caller contract. |
| Graphics ownership | SA2B snapshots command/resource data into queued frames with bounded backpressure (`gx.cpp`). | Consider the cooperating handoff and resource lifetime together. Our accepted route still needs real BIOS/GX ordering, CPU-visible copies and PE/EFB observations; whole-frame buffering alone does not establish that contract. |
| Title-specific graphics | SA2B's `gx.cpp` embeds HUD return addresses such as `0x8001E76C`, an anchored routine interval and Ninja projection rules. `Ctx::call` also contains task tagging. | Keep such bindings and enhancements in title packages. They are not general GX or CPU behavior and must not enter the shared provider unnoticed. |
| Native audio | SA2B's mailbox path starts an AX protocol after an upload without identifying arbitrary microcode (`dsp.cpp`, `ax.cpp`). gcn-recomp's JAudio provider recognizes explicit microcode hashes (`hw/jaudio.cpp`). | Borrow a supported protocol/mixer with explicit code identity and tested outcomes. SA2B AX is not a universal replacement for Wind Waker JAudio or BIOS DSP. Keep the corresponding LLE/static-native route functioning. |
| Static execution claims | SA2B contains interpreter-backed modification/override paths (`fixes.cpp`, `ctx.h`). | A static base translation does not prove zero interpreter execution for every optional feature. Accepted-route counters must cover enabled patches and providers too. |

## Generalization checks for each adoption

Record supported SDK/microcode variants and binding identities. Separate
hardware register/format constants from game PCs, object layouts, actor tags
and per-title frame-step assumptions. Exercise changed placement, sizes,
overlap, invalidation, interrupts and ordering at the actual interface. Use
functioning LLE replacements and representative mixed builds; agreement
between two Aurora-derived paths alone is not an independent graphics oracle.

Cross-title source comparison is useful but insufficient. Keep additional-title
execution unverified until actual suitable fixtures can be run, and measure
each title against its own normal cadence. SA2B's nominal 60 Hz and Wind Waker's
30 Hz are not directly comparable performance scores.
