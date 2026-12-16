# Machine reference and native implementations

gcnllr is a new repository with a fresh orchestration/build layer. Its first
implementation uses substantial donors rather than rebuilding their useful
systems. The owner explicitly authorizes whole-runtime forks, changed APIs,
and one HLE implementation owning several low-level systems.

Owner clarification, 2026-10-23: build a fresh LLE/HLE bridge with two functioning
implementations behind interchangeable caller contracts. The LLE correctness
implementation may be slow; expedited HLE may replace multiple subsystems or
the service stack. Select implementations at build time. No inherited API,
CPU implementation, prototype architecture or backward compatibility obligation
constrains the design. ModernGekko is replaceable, with a preference to avoid it
where practical. A substantial performant-runtime fork with added real firmware
boot is authorized. The default disc path uses the [HLE boot provider](FIRMWARE.md).
Only the original IPL provider establishes actual reset and menu behavior.

Pristine BIOS operation remains an open gate. The owner deferred its remaining
timing/audio issue on 2026-10-24 so Wind Waker can proceed in its own fresh
title repository, using this framework and decompilation annotations.
The native CPU in the reference is already compiled host code; "reference"
does not mean an interpreter-only product. Interpreter misses remain visible
development coverage, not a completed static-CPU claim.

The earlier reference composition's optimized Windows CLI has independent build-time
`graphics`, `firmware` and `clock` provider groups. HLE implementations retain
their optimizations; selecting LLE replaces the cooperating provider group.
All eight compositions boot the checked real BIOS route. Exact firmware/clock
comparisons and unresolved graphics differences are recorded in
[GameCube Menu service history](https://github.com/mstan/gamecube-menu-recomp/blob/main/docs/BIOS-SERVICES.md). [DSP-AOT.md](DSP-AOT.md) documents the
additional static native DSP execution choice and its interpreter floor.
Those composition results do not qualify substitution in the newer RecompCore
machine. Its software-GX and static-DSP replacement wiring remains open.

Player builds use native dispatch with a linked, counted interpreter fallback.
A compiled-code miss executes on the live CPU through the observed memory bus
and returns to native dispatch. Exit reports and development diagnostics show
the actual native and interpreted work; zero fallback is not a player gate.
`GCNLLR_EXECUTION_PROFILE=qa-stop-on-miss` builds the separately named
`gcnllr-native-reset-qa` coverage product. Player products have no runtime
stop-on-miss control. Bounded hitch events and per-field costs are enabled in
every build and saved in the session at exit. Development-only diagnostic
histories remain separate. The TCP transport is compiled and linked only when
`GCNLLR_DEVELOPMENT=ON`, and starts only for an explicitly selected port. QA
selection and review packaging do not enable it. Control-driven owner reviews
use optimized development builds and are never publishable. Ordinary players
link none of it; release packaging rejects development builds and
listener-bearing executables. The current emitter is salvaged DolRecomp code,
including its disclosed ancestry; it is a replaceable CPU compiler component,
not adoption of a ModernGekko runtime architecture. Aurora supplies native
graphics/host services and does not supply a PowerPC CPU compiler.

## Ownership

| Boundary | Reference implementation | Native Wind Waker implementation |
|---|---|---|
| Reset and boot | Real reset at `0xFFF00100`, BS1, DMA-loaded BS2/IPL | HLE disc initialization or original IPL, retail apploader, DOL and guest-loaded RELs in one CPU/MEM1 |
| Gekko | Corrected DolRecomp C, actual guest state, reported interpreter fallback | Adapted donor AOT module, verified live REL bindings and actual native continuations |
| Memory, exceptions and execution | MEM1 aliases, locked cache, MMIO, PI/decrementer and device progression in imported LLE runtime | GXRuntime memory, exception, event and host service ownership |
| Graphics | GX FIFO → CP/XF/BP/PE → software EFB/XFB; optional Vulkan | Machine-owned LLE CP/PE and VI with adapted GXRuntime/Aurora renderer; software renderer port in progress |
| Audio | DSP LLE/static AOT, real microcode/ROM, ARAM and AI/DMA | Donor DSP HLE/ARAM/AI and adapted PCM delivery; low-level replacement port remains open |
| Firmware peripherals | EXI mask ROM, SRAM, RTC, memory cards; SI; DI | Shared real EXI/RTC/card devices plus native DI/SI; no manufactured title startup state |
| Persistence | Raw card and SRAM images inside an explicit session directory | Real EXI raw-card programming/atomic persistence; native save/reload checked on copies |
| Host and diagnostics | Win32 presenter/audio and localhost debug server | Our machine executable, debug/input/capture interface and adapted host services |

The reference is a bounded functioning floor, not a claim of exhaustive
hardware emulation. Its existing code was salvaged for needed behavior and
tests, not as authority for old HLE restrictions. The currently vendored
Windows reference host needs portability work; portable CPU/compiler tests
and a native donor Linux route are distinct from a validated Linux IPL host.

## Original IPL boot construction

The cold build starts with only the owner's firmware and tracked sources:

1. Build the compiler, descrambler and ROM-free tests.
2. Descramble the supplied IPL and compile its small BS1 ROM body.
3. Execute the real reset boot and compare actual BS1 DMA output with the
   offline descramble. No old generated tree is used.
4. Run that bootstrap with actual interpreter execution of loaded stage two;
   capture the guest-installed exception handlers and post-DMA code.
5. Compile the loaded code, handlers and BS1 into the final native IPL module.

This avoids the old circular build which needed a functioning stage-two
module to obtain the bytes needed to compile that same module. The bootstrap
does not manufacture handlers or use a captured menu as initialization data.

All generated trees and dependency/build caches are outside the source tree.
The fixed donor revisions are in `donors.lock.json`; BlueWake retains its own
transitive dependency lock. Its modern runtime is an eligible donor despite
its RecompCore/ModernGekko ancestry. No claim of an independent oracle follows
from comparing two Dolphin-derived implementations.

## Native service policy

Use the larger boundary when it removes meaningful cost: graphics submission,
resource ownership, audio mixing, thread/event services or an entire runtime.
Callers determine which state, results and ordering matter. Private LLE state
does not become an HLE obligation solely because it exists in the reference.

Neither implementation must execute alongside the other in the product.
Both may share parsers, tests or low-level helpers. Their source/build/cache
identities remain separate. Promote HLE only with exercised contract and
performance evidence; preserve useful experiments without claiming speedups.

## Coverage

The reference records actual native misses by content identity. Its AOT module
activation verifies live guest code before entering a native chunk. Disc/title
profiles must match the actual binary revision, not merely a game name.
The native donor's reported fallback and generated coverage need separate
measurement. A strict-AOT acceptance gate is distinct from a game boot gate.

Boot code and discovery builds may add content-verified code variants from
actual execution. These are executable-code candidates, never machine-state
initialization. Physical exception handlers retain their original PC namespace;
cached overlay bodies cannot silently rewrite physical/uncached PCs. This is
bounded reference/discovery tooling. The preferred complete title pipeline must
adopt the donor's proper REL identity/relocation/binding approach; accumulating
captured heap pages alone is not a general multi-title architecture.

The developing native REL path now generates all 415 original-disc executable
sections at a compiler-local address. At runtime it finds the guest's actual
OSModuleInfo list, checks section sizes and immutable instruction bits, and
binds a per-section address bias. PC/LR/CIA remain actual guest addresses.
Linked immediate/displacement operands are read by fixed native instruction
bodies, rather than interpreted or guessed from captured heap placement.
The real loader still owns the bytes and relocation. Rebinding invalidates
native eligibility; changed opcodes/register fields fail verification.

`machine-native` uses the first-class build-selected Aurora GPU replacement. A
dedicated service library adopts the donor's native command processor, geometry
batches, resource bindings and Aurora renderer directly;
it excludes the BlueWake executable and direct-title startup. The default native
translation unit excludes the old packet frontend and GXCore state/vertex
preparation. Shared GPU copy/presentation kernels remain useful. The machine's
FIFO DMA ring feeds that frontend, and actual GPU copies write back through
machine-owned MEM1 callbacks before PE completion. CPU, firmware, disc, cards,
VI and DSP/audio remain owned by the real-boot machine. This is an implementation
under qualification, with current limits in STATUS.md; its build is not a
gameplay or performance acceptance claim.

Current-build snapshots may support debugging. Cross-version/backend snapshot
compatibility, live HLE/LLE migration and product dual execution are not goals.
Native in-game progress remains a persistence contract.
