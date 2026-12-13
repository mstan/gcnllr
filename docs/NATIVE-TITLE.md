# Native title modules

The optional `GCNLLR_FAST_TITLE_DIR` consumes private translated source and a
`sources.cmake` file. An empty value preserves the existing build. The module
executes on the machine's CPU state, RAM and bus; it does not initialize a
title, mount a substitute machine, or invoke a donor executable. Actual
reset/IPL, disc detection, retail apploader, DOL loading and REL binding remain
owned by this runtime.

The first consumer was the fresh Wind Waker repository; this page records
that block-native experiment. Wind Waker now builds only through the shared
function-native recipe of `tools/title.py build`. Its former preparation tool
adapted the pinned BlueWake/RecompCore/DolRecomp sources, including direct calls,
prepaid blocks, inline FP, register save/restore and native SDK/J3D/search
services. The per-instruction numeric helpers are compiled C operations;
linking them does not introduce an opcode interpreter or JIT. Runtime CPU/DSP
journals remain necessary to establish zero fallback on a route.

Code entry requires matching live DOL bytes. Instruction-cache invalidation
revokes cached verification. Direct calls retain the canonical exception,
interrupt and debug boundary checks; observations are never approved by
invented clear flags. The read-only PI query does not acknowledge an interrupt.
The current module has one CPU owner per process, matching the machine floor.

SDK replacements are a separate build-time choice in the title generator.
The LLE choice omits native kernels and entry hooks while retaining CPU and
memory optimizations. The translated instruction bodies remain available;
unsupported native inputs also decline to them. No live switching is required.
The window size is a compiled choice and is recorded with source identities.

This integration is **experimental**, not a normal-speed qualification. Private
operation comparisons currently cover 832 SDK cases, 256 J3D cases, 256 string /
stage-name searches and 384 memory cases. They compare actual translated
instruction bodies or the maintained bus with native outcomes. Search checks
use a quiet caller; they do not establish interrupt-time resumption correctness.
Unobserved internal bookkeeping is distinct from guest registers, memory,
elapsed work and observable callbacks.

The comparisons exposed two numerical concerns: older emitted paired
multiply-adds used separate float operations, and this build's float-FMA path
differed from the newer instruction semantics. The title adapter therefore
uses the pinned newer numeric implementation and its fused-double/single-rounding
rule. Do not weaken the correctness contract to make a donor pass.

The corrected ordered-GPU-read route (`ww-ordered031`) still failed at 11.52
game updates/sec. The 14-chunk forced-inline candidate (`ww-forced034`) measured
13.55 updates/sec, 62.89 ms main-thread CPU work per update and 1,495 underruns
over 20.88 seconds. Its measured total host load was 44.25%. A subsequent first
shared-page REL-cache candidate (`ww-rel035`) measured 10.53 updates/sec and
83.90 ms CPU work per update at 80.27% host load: this is not a speed win.
Both runs completed with zero CPU/DSP interpreter execution and native misses.
Actual captures show the rendered Outset beach, not a donor executable.

The REL regression reproduces repeated whole-section verification when cached
sections share a memory page. A multi-owner index fixes that defect; its compact
page summaries, mutation/rebinding behavior and bitmap boundary slots are tested.
The memory adapter also avoids repeated dirty-page bookkeeping only after both
required effects are recorded. CRC consumption rearms it, and any native code
binding revokes elision before use. The latest full ROM-free suite passes 59/59
checks (6.82 seconds); source/compiler receipt checks pass separately.

The broader 206-chunk candidate includes the donor's deferred memory observations,
reduced deadline checks and direct boundaries. It is being built with Clang on
the same MinGW64 machine ABI. It remains unmeasured and is not the qualified
default. A successful compile, a host-present count or interpolation cannot close
the speed gate. The delayed BIOS issue remains separately deferred as
[#1](https://github.com/mstan/gcnllr/issues/1).

The donor comparison has an additional service difference: its log explicitly
enables Dolphin DSP HLE, while our tested route uses native DSP AOT. Donor DSP
HLE is a possible reusable service replacement if measurements justify it, with
the functioning native DSP floor retained. It has not been transplanted here.

Prepared modules can be passed to the framework's integrated `build --title`
command or the title builder using `--native-title DIR`. Optional
`--native-title-clang EXE` selects Clang C objects on Windows MinGW64; an empty
compiler selection retains the parent compiler. Other hosts keep that existing
build path. Source manifests are verified before and after compilation, stale
module/compiler cache selections fail before receipt creation, and the actual
compiler hash is recorded. This is build selection, without a runtime switch.
The complete cold title workflow and updated framework pin are still pending.

Generated guest code, original media, native cards, local captures and build
outputs stay outside Git. Donor pins, licenses and adapted-file identities
must accompany a reproducible preparation. See the title's `tools/native_cpu.py`
and the retained private operation/route evidence for the current experiment.
