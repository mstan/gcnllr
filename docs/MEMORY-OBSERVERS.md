# Native CPU memory observers

Prepared integration only. Neither this branch nor the `bytes` provider is
performance-qualified or the default. The current candidate is being measured
separately under central `beads-dvy.1.8`; do not promote this branch from builds
or component checks alone.

The normal native REL producer accepts a fresh `--memory-mode` selection. It is
immutable preparation/build provenance, recorded in the CPU receipt and CMake
attachment. A rebuild cannot silently reselect it. Use fresh original prepared
inputs and output directories to change the choice; do not edit a receipt.

| Choice | Compiled behavior | Ownership binding |
| --- | --- | --- |
| `guarded` | Existing page checks followed by exact owner preparation | Module-owned page array; maintained default/reference implementation |
| `bytes` | Exact scalar-span flag-word checks, published by the GPU copy owner | Versioned byte-map capability, plus the original page array |
| `eager` | No pending ownership permitted | No page array; deferred-copy hosts reject it |

The byte index is32MiB per fixed CPU module, separate from MEM1 and its8KiB
page array. It is private observation metadata, not guest RAM or enhanced
presentation data. The copy owner updates only active row/slice ranges. Pending
byte references are balanced across the original conservative publication order;
replacement publication must not erase a still-live producer. The byte array is
owner-thread-only; existing concurrent consumers retain the atomic page query.

The module and matching host bind before the first GPU publication. Arrays
outlive successful owner shutdown. Failed materialization retains ownership and
flags, and CPU helpers fail without performing the dependent read/store. Alias
resolution and partial writes retain the existing caller contracts. General
pointer/range checks remain; a separate resolved-pointer experiment is not part
of this provider.

`tests/test_memory_bytes.c` compares the index against existing exact ownership
queries across strided padding, replacement/slices, access preparation, failure
and retry. The guarded memory fixtures remain unchanged. Component agreement
does not establish game speed, save correctness, portability on another target
or the full HLE/LLE/mixed-provider acceptance gate.

Before adoption, measure actual rendered gameplay against the accepted control
with original clocks and audio emulation, retaining cadence, CPU cost, native
errors, materializations, host load and frame evidence. Only then finish normal
framework/title builds, provider substitutions, native saves and sustained
playability/headroom qualification. Preserve the owner-accepted BIOS baseline.
