# Static native DSP execution

The `machine-native` CLI defaults to the portable ahead-of-time DSP backend;
`--dsp aot` also selects it explicitly. `--dsp lle` retains the functioning
interpreter floor and remains the reference-profile default. Performance
qualification remains open. The selection is fixed in each binary and its
receipt; AOT artifacts carry a separate `-dsp-aot` suffix.

The compiler reads full, private IROM and uploaded IRAM images offline. It
resolves opcode/extension handlers and instruction sizes, then emits C++
native bodies with fixed semantic calls and constant instruction operands.
Identical instruction bodies are shared. The semantic operators come from
the vendored Dolphin LLE implementation; their GPL notices remain intact.
Original compiler/engine code is MIT. Reuse of semantic code does not make
the native route call `Step`, `ExecuteInstruction` or the interpreter opcode
dispatcher. It does not allocate executable memory or compile code at runtime.
This first implementation is opcode-specialized AOT, not an optimizing DSP
basic-block compiler. No performance gain is assumed from its existence.

Bindings require both the complete image hash and exact word equality. Real
IRAM uploads and current-build snapshot restores rebind the catalog before
execution. Changed code cannot keep executing an old body. Existing analyzer
passes still identify loops/idle locations on upload; analysis is not runtime
native-code generation. Native skip operations use precomputed sizes.

The native engine preserves the floor's budget/idle cadence and checks
exceptions before selecting the resulting PC. It shares loop-end bookkeeping
and extension writeback semantics. Native and interpreter retirements have
independent counters. Strict builds stop before interpreting a missing DSP
image/PC. Development builds record it, interpret it and capture the actual
code image for an offline rebuild. A completed journal, positive native count,
zero interpreter/miss counts and no failure are required for a zero-fallback
claim. Missing, malformed or incomplete evidence cannot qualify.

## Reproduce

```powershell
# First build the real CPU/IPL path with the known DSP floor.
py -3 tools/gcnllr.py build --work-root G:/Temp/Codex/gcnllr --bios F:/path/to/bios --dsp lle --strict

# Discover BIOS uploads in a fresh muted session and compile the private catalog.
py -3 tools/prepare_dsp.py --work-root G:/Temp/Codex/gcnllr --bios F:/path/to/bios

# A build with --dsp aot also prepares the catalog automatically when no
# explicit --dsp-aot-dir is supplied. No title or game image is involved.
py -3 tools/gcnllr.py build --work-root G:/Temp/Codex/gcnllr --bios F:/path/to/bios --dsp aot --strict
py -3 tools/check_bios_composition.py --work-root G:/Temp/Codex/gcnllr --bios F:/path/to/bios --session native-dsp --dsp aot --dsp-aot-dir G:/Temp/Codex/gcnllr/reference/dsp-aot/catalog
```

Private generation and discovery data stay under the explicit work root.
The preparation receipt checks firmware, compiler/table identities, captured
code images and generated output hashes before reuse. Build receipts embed
the catalog identity and actual executable hash. No firmware, captures,
generated DSP code or user saves belong in source control.

The ordinary ROM-free suite includes an exhaustive 65,536-word decoder check
against the floor's actual tables, plus 756 public synthetic native instruction
and extension cases. The execution comparison checks registers, stacks,
DRAM/IRAM, IFX/mailboxes, interrupts and retired counts. Further checks cover
cycle budgets, exception entry, static skip lengths, changed-image rejection,
development fallback, strict zero-interpreter failure, rebinding and a forced
hash collision. These comparisons are against shared semantic operators;
they are not an independent hardware oracle or exhaustive DSP ISA proof.

Real-reset route `bios-dsp-aot47-h-h-h` executed 565,765,101 native DSP
instructions, zero interpreted DSP/CPU instructions and zero misses. All five
captured screens and the 30 seconds of captured PCM match interpreter route
`bios-dsp-discover46-h-h-h` exactly. Actual code bindings include the DSP ROM
and two BIOS uploads. The initially halted IRAM is unbound and never executed.
Unsupported firmware/uploads need discovery and recompilation. Title DSP
coverage and whole-game audio are outside this BIOS-only check.

All eight follow-up provider compositions (`bios-contract-aot51-*`) also run
DSP AOT with zero CPU/DSP fallback or native misses, including all three LLE
groups together. Native DSP counts range from 565 to 579 million. The complete
ROM-free suite passes 52/52 checks, including native DSP, strict/development
failure policies, generated-catalog cache integrity and independent MMIO clocks.

This proves bounded execution/output agreement. It does not establish audible
quality or uninterrupted speaker delivery. The paced cube interval passes, but
the memory-card screen still underruns; see [BIOS-SERVICES.md](BIOS-SERVICES.md).
