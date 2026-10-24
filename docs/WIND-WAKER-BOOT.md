# Integrated Wind Waker boot

2026-10-24. Title source: private `mstan/windwakerrecomp`; central tracking:
`beads-oib.1`. This is the real-IPL machine with native graphics services,
not a donor executable or direct-title startup.

The local `ww-noop008` route reaches the rendered title / PRESS START screen
at VI field 2400 after actual reset/BS1 DMA, retail apploader, verified native
DOL activation and guest-loaded native REL binding. Its completed CPU journal
reports zero interpreter instructions and zero native misses. DSP execution
uses the functioning LLE interpreter for this bring-up. The 52-second unpaced
diagnostic includes checkpoints and does not qualify speed, audio, gameplay
or saves. Captures, journals, session identities and original media remain
private under `G:/Temp/Codex/gcnllr`.

## Defects isolated on the real route

1. The Nintendo-logo stall had a pending CPU external DSP interrupt while
   microcode masked it. The CSR request remained set after unmasking, but
   only a new CPU write reconsidered it. Common DSP exception dispatch now
   reevaluates the latched request at eligible instruction boundaries. Both
   static native DSP and LLE use that path. The regression checks pending
   retention, delivery and return PC, masking and exactly-once behavior.
2. After that fix, a J3DDrawBuffer object became all `FF`. CPU watchpoints
   did not account for the writer. A GPU copy span proved a 5120-byte tile
   row at `0x00684D20` overran the expected 2560-byte row into the object at
   `0x00685720`. The retail SDK encodes Z16 as real copy format `0xB`; the
   native donor decoder omitted this case and selected 32-bit Z24X8. A
   guarded generated-source adaptation selects 16-bit Z16. The real GPU
   regression checks a half-scaled 8x8 copy occupies one 32-byte tile and
   preserves the adjacent sentinel. It fails on the preceding library.
   The software LLE floor already handles real format 11 with 32-byte tiles.
3. The native core explicitly classifies incomplete primitives as legal
   zero-fragment no-ops, but the adapter treated every `ok=false` plan as an
   error. It now accepts only the explicit incomplete-topology reasons with
   an empty index list. Other failed plans remain errors. The GPU regression
   verifies an incomplete quad is accepted and subsequent work still runs.

These changes preserve actual MEM1 writes, completion ordering and unsupported
work diagnostics. They do not bypass guest success flags or promote the
secondary PC-zero crash caused by overwritten memory into a code-coverage miss.

Validation: 56/56 ROM-free checks pass after rebuilding the affected targets;
the real GPU service contract passes. The bounded five-menu BIOS regression
`bios-ww-services114` matches baseline53's five framebuffers and complete
30-second PCM byte-for-byte, with a complete zero-fallback CPU journal. This
does not reopen or close the deferred sustained BIOS delivery issue.

Wind Waker's matching decompilation supplies verified symbol, source-unit and
member-layout annotations in the title repository. DOL and all 415 REL
identities are checked before import; live REL addresses come from real loader
bindings. These annotations identify the failed caller and observe game-loop
counters and player state without replacing game code.
