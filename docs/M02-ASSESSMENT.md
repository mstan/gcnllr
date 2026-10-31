# M02: native CPU and memory operation ownership

2026-10-31: next serial assessment, central `beads-dvy.1.8`, related to
`beads-2wy8.1`. No replacement is implemented or adopted yet. BIOS remains
accepted; accepted504 CPU/host and build-time floors remain controls.

## Evidence selecting a wider boundary

The [G01 profile](G01-ASSESSMENT.md) records483/650 main-thread samples in the
CPU module, including343 generated chunks. The [S01 bundle](S01-ASSESSMENT.md)
halves native turns without a useful runtime gain. Its four intervals have zero
resident GPU materializations, so another readback-removal change is not selected
by that route. Existing native math/vector/J3D/skinning/game-math providers run.
The actual pinned donor DLL also exports those provider groups, verified against
its build provenance in private H/donor-built632-assessment.json.

This does not establish that guards, register publication or any single helper
explains the CPU group. Avoid another speculative per-boundary tuning package.
Use exact sampled host instructions from the existing616 profile to select the
next coherent execution/memory replacement or whole native operations.

## Bounded prepared attribution

H/m02-instructions636-job.json reads four hot native functions from the actual
profiled593 DLL, with verified CPU/map identities, using LLVM disassembly.
It retains exact sampled instruction/context, direct references to known CPU
state/page-map regions and generated-code identities. Limit:8MiB decoded code,
no guest launch, no new sampling session. Budget: build-class1CPU,0GPU,1GiB RAM,
0.1GiB workspace. The first request launched no jobs because another timing
lease was active; next coordinated retry is not before2026-10-31T12:59:31Z.

Direct-reference counts alone will not attribute indexed memory, prior address
setup, helper calls or inclusive cost. Inspect the actual contexts before choosing
an implementation. Keep generated disassembly private, alongside guest-code
build artifacts; do not commit it.

## Replacement constraints

Preserve the functioning original native CPU and guarded-memory providers.
Prefer wide ownership of CPU register/dataflow, memory preparation and consumers
where measurements justify it. Retain all CPU/DMA/GPU observations, failure and
ordering semantics, native saves, portable build paths and build-time selection.

A protected-RAM provider would need to cooperate with existing writer-generation
watching, materialization, partial writes, foreign-thread restrictions and
terminal errors. A local-register provider would need actual publication/reload
at external observations and callbacks. These are hypotheses, not selected or
qualified implementations. An unchecked eager CPU with deferred GPU bytes is
not an acceptable shortcut.

After a coherent candidate builds, run short matched rendered gameplay A/B with
original clocks and enabled audio before expanding correctness qualification.
Require actual guest cadence, CPU cost, native counters and raw host-load/frame
evidence. More native coverage or fewer bookkeeping calls cannot establish a win.

H is `G:/Temp/Codex/gcnllr/diagnostics/services356-critical-path`.
