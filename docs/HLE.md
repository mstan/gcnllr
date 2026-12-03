# HLE and LLE: compatible interfaces, freedom inside

Owner policy, 2026-10-03. This document defines the shared HLE/LLE design
policy for projects using this template. It describes requirements and design
examples; it does not claim that any particular project has implemented the
build options or replacements shown here.

**Keep a functioning LLE implementation. Let HLE take substantial shortcuts.
Choose between them at build time. The interface to and from callers is the
critical contract. Inside the replacement, "the sky's the limit."**

The owner accepts extremely small differences that a player would normally
not notice in exchange for substantial performance gains. HLE is the
default build. It does not have to reproduce the original instructions,
internal data structures, intermediate states, hardware steps, or exact
timing. Preserving those details by habit can defeat the purpose of HLE.

Read this with [PRINCIPLES.md](PRINCIPLES.md#hle-policy), which establishes the
functioning LLE floor. Use [OPTIMIZATION.md](OPTIMIZATION.md) to investigate
cost. Current owner instructions take precedence over template wording.

Current player coverage policy: native instruction misses continue through an
always-linked, counted interpreter and are reported at exit. Stop-on-miss belongs
only to a named QA build. This instruction-coverage contract does not require
general live switching between whole HLE and LLE subsystems. Guarded guest-RAM
and loaded-image writes are supported; original on-disk images remain read-only.

Quick links: [agent instructions](#1-instructions-for-agents),
[why both exist](#2-why-both-exist), [build selection](#3-build-time-selection),
[caller contracts](#4-define-what-callers-can-observe),
[internal freedom](#5-freedom-inside-hle),
[timing](#6-timing-model-what-the-game-needs),
[allowed differences](#7-how-forgiving-hle-can-be),
[validation](#10-validate-the-contract-you-actually-promised), and
[common mistakes](#14-common-agent-mistakes).

## 1. Instructions for agents

Apply these decisions without asking the owner to justify them again:

1. **Maintain both implementations for different purposes.** LLE supplies the
   faithful reference and accuracy-oriented build. HLE supplies a practical,
   faster implementation for normal play. Every HLE-replaced service needs its
   functioning LLE counterpart, including services whose HLE already works.
   Implement a missing LLE route; visible HLE success does not waive it.
2. **The developer selects HLE or LLE when building.** Do not add an in-game
   toggle, launcher option, environment switch, or runtime policy selector.
3. **Keep callers compatible.** Define the inputs, outputs and effects that
   callers depend on. Either build must satisfy that interface within its
   stated accuracy policy.
4. **Give HLE freedom internally.** Entire routines and subsystems may be
   replaced. Batching, caching, native libraries, GPU work, different
   algorithms, and approximate timing are legitimate options.
5. **Keep LLE working, even if slow.** A deleted implementation, broken build
   preset, or old commit that might still compile is not a maintained floor.
6. **Judge the actual tradeoff.** Check the required behavior and measure the
   benefit. An internal trace difference is not automatically an HLE bug.
7. **Do not invent live-switching obligations.** No HLE-to-LLE state
   conversion, mid-operation resume, dual execution in the product, or
   cross-build savestate compatibility is required.
8. **Use the authorization already given.** Small, practically unnoticeable
   approximations are allowed. Do not demand new permission for each timing
   estimate or instruction sequence removed. A material gameplay change is a
   different scope decision.

The concrete failure behind this policy: during the MPH issue 44 discussion,
agent guidance first required exact cycle and IRQ timing, then required live
state handoffs between implementations. The owner had asked for a fast HLE
implementation and a separately buildable LLE implementation. Those extra
requirements constrained the optimization and repeatedly forced the owner to
explain the same intent. Do not recreate them under different names.

## 2. Why both exist

| Implementation | Main job | What success means |
|---|---|---|
| LLE | Execute/model the original program and machine faithfully | A functioning accuracy reference that can expose incorrect assumptions |
| HLE | Perform the required job efficiently on the host | Compatible caller behavior, acceptable player experience, and useful performance |

LLE answers questions such as: what did the original routine return, which
memory did it change, when did it notify another component, and what does an
unusual input do? It supports reverse engineering and debugging. When an HLE
implementation is wrong, developers can build LLE and investigate with it.

HLE uses that knowledge to do less work. It can replace an instruction stream
with a native operation or replace a collection of device interactions with a
higher-level service. The purpose is to remove a real cost while delivering
the behavior the game needs.

Maintaining LLE does not require shipping its replacement bodies in the HLE
executable. "Above the LLE floor" describes the development foundation and
availability of an accuracy build. It does not mean an HLE call must execute,
shadow, or keep a live copy of the LLE operation underneath it.

LLE is also not synonymous with an interpreter. Static recompilation or a
native device implementation can preserve low-level semantics. Conversely,
being compiled to native code does not make a routine HLE. The distinction
here is how much of the original mechanism the implementation models.

Build a functioning floor for the behavior being replaced. An existing
working floor is sufficient to begin useful HLE work; do not turn "LLE
first" into a demand to perfect every unrelated corner of an entire console
before optimizing one understood subsystem. State the floor's known limits.

## 3. Build-time selection

Select the implementation in the build configuration and produce a binary
with that selection fixed. A project may select per subsystem or per routine
family; it does not need one all-or-nothing setting for the entire program.
For example, one build can use HLE geometry and LLE audio, while another uses
LLE for both. Those choices remain fixed while each binary runs.

The developer changes the configuration and rebuilds to change the choice.
The HLE configuration is the normal player default. An LLE configuration
must remain documented, buildable and runnable.

Use separate output/cache identities when the choice affects generated code
or compiled artifacts. Record the effective choice in build metadata and
diagnostic output so a bug report identifies what actually ran. Resolve the
selection once in the build system; avoid independent flags that let codegen,
the adapter and the linker disagree.

An illustrative CMake arrangement:

```cmake
# Example only: these are not established option names in existing projects.
set(GEOMETRY_IMPL "HLE" CACHE STRING "Geometry implementation")
set_property(CACHE GEOMETRY_IMPL PROPERTY STRINGS HLE LLE)

if(GEOMETRY_IMPL STREQUAL "HLE")
    target_sources(game PRIVATE geometry_hle.cpp)
elseif(GEOMETRY_IMPL STREQUAL "LLE")
    target_sources(game PRIVATE geometry_lle.cpp)
else()
    message(FATAL_ERROR "GEOMETRY_IMPL must be HLE or LLE")
endif()
```

Both files implement the same caller-facing symbols. A build uses the chosen
implementation. A project may instead select during code generation or
through another equivalent build mechanism.

No runtime switching is part of this architecture. In particular:

- HLE need not preserve the ability to resume halfway through the original
  instruction stream.
- HLE need not continually materialize LLE device state for a future handoff.
- The shipping executable need not carry a second implementation or a runtime
  branch at every call.
- Unknown cases do not create a blanket requirement for automatic LLE
  fallback. Implement them, limit the supported build scope honestly, or
  select the LLE implementation when building for that scope.

Existing native-code/interpreter coverage fallback is a separate concern.
Likewise, an HLE implementation can use shared low-level helpers where useful.
Neither fact turns HLE/LLE build selection into a player preference. Do not
design general runtime fallback or migration infrastructure without a separate
request.

## 4. Define what callers can observe

**Write the contract at the interface actually used by callers.** A C
signature is part of the contract, but often does not describe all of it. A
replacement entered from guest code may also need an adapter for registers,
guest addresses, stack state and continuation.

| Contract area | Questions to answer |
|---|---|
| Scope and entry | Which routines, commands, ROM/firmware variants and input classes are supported? Can execution enter at an interior address? |
| Inputs | Which arguments, registers, buffers and persistent state does the operation read? What are their representations and units? |
| Outputs | Which return values, flags, buffers, handles and status fields does the caller use? |
| Memory | What are the size, layout, alignment, ownership and alias/overlap rules? Can the caller retain a pointer or modify the data later? |
| Continuation | Where does execution return? Which CPU mode, stack and caller-required registers must be valid? |
| Side effects | Which callbacks, notifications, device commands, files or game-visible state changes must occur? |
| Ordering | Which outputs must be ready before a status flag, callback or dependent operation can observe them? |
| Time | What timing is actually part of the caller's behavior? Which internal delays can be removed or approximated? |
| Lifecycle | What does initialization, reset, cancellation, shutdown and supported save/load do within this build? |
| Failure | What does an unsupported or invalid input mean? How is failure reported without pretending the job succeeded? |

The contract need not be huge. A pure vector routine may need a short table
covering buffer layout, overlap, rounding policy and return behavior. A sound
service needs more because it has queues, callbacks and persistent state.
Use the smallest interface that expresses the real dependencies.

For guest routines, establish the actual calling convention. Do not assume
that a textbook platform ABI describes custom assembly, scratch-register
dependencies or an interior entry. Preserve the state the caller needs;
unobserved temporary registers and stack scratch do not acquire importance
merely because LLE happened to write them.

If an implementation's private state is read directly elsewhere, that state
is part of the effective interface. Options include preserving the required
representation, adding an adapter, or expanding the replacement to own those
consumers too. A broader boundary is often better than mirroring a large
amount of obsolete internal machinery.

Callbacks and interrupts are callers too. So are other emulated processors,
device consumers and code that reads shared buffers. Include the observers
that exist; do not invent imaginary observers as a reason to preserve every
internal write.

## 5. Freedom inside HLE

Once the interface is understood, choose the host implementation that best
serves the job. Permitted techniques include:

- Replacing a whole routine, loop, command processor, or subsystem with native
  C/C++, a suitable library, SIMD, or GPU work.
- Batching many small operations into one larger operation.
- Using a different algorithm or data structure, precomputing results, and
  caching results with a valid way to notice changed inputs.
- Removing polling loops, instruction dispatch, per-instruction memory
  helpers, and timing bookkeeping that the HLE model does not need.
- Processing buffers in bulk, keeping working data in host memory, and
  publishing only the outputs the caller requires.
- Modeling a device's service at a higher level instead of replaying its
  register traffic or microcode.
- Approximating elapsed guest time, arithmetic or presentation where the
  resulting difference fits the permitted player-visible tradeoff.
- Using verified game-specific knowledge. A useful replacement does not have
  to support every title before it can help the title under investigation.

HLE does not have to simulate the path the original machine took to reach a
result. It must deliver the promised result and effects through the agreed
interface. Exact results are welcome when cheap; reproducing irrelevant
internal work is not a virtue.

Sometimes the useful optimization is much larger than a leaf function.
Replacing a small arithmetic helper while retaining thousands of dispatch,
polling and transfer operations may leave the bottleneck intact. Consider an
entire transform-and-submit operation or a command batch if that boundary is
understood. Do not restrict HLE to tiny pure functions as a policy.

"The sky's the limit" is implementation freedom. It does not turn returning
success without doing a required job into an implementation. Computing the
required output with a different algorithm is HLE. Silently dropping required
work is a defect. Deliberately changing game rules is an enhancement decision.

## 6. Timing: model what the game needs

Distinguish host execution time from guest time. A PC routine may execute much
faster while reporting an estimated duration to the game. Conversely, exact
guest cycle accounting can consume host time even though nobody sleeps for
those cycles. HLE may reduce both the work and the bookkeeping.

No universal cycle-by-cycle equivalence rule applies to HLE. Depending on the
interface, an implementation may:

- charge time once per operation or batch;
- use a fixed or input-dependent duration estimate;
- process an operation atomically instead of yielding at every old slice;
- remove a busy wait and arrange the required completion event directly;
- eliminate internal hardware stalls while maintaining useful external pacing;
- preserve broad frame/audio/event relationships without reproducing each
  original IRQ delivery point.

Do not artificially preserve a slowdown merely because the original hardware
or LLE path took longer. Retaining a wait is justified when the caller depends
on it or when removing it causes an unacceptable change.

Time can affect event order. A small clock difference can matter if one
processor reads a buffer before another finishes it, or if a callback observes
an incomplete operation. Investigate the specific dependency and choose a
compatible higher-level model. This is a reason to understand completion and
ordering, not a standing demand to restore every original timing step.

Also distinguish computation speed from game speed. Removing host overhead
should not accidentally make normal movement, music, animation or input run
too fast. Keep the pacing the game and player need; approximate internal work
as aggressively as the supported behavior allows.

For networked play, a tiny local difference may become a peer disagreement.
Define the supported build/protocol combination and its deterministic
behavior. Identical HLE peers can be deterministic without matching LLE's
internal timing. Do not promise HLE/LLE cross-play without evidence, or use
netplay as an automatic reason to ban HLE. See [NETPLAY.md](NETPLAY.md).

## 7. How forgiving HLE can be

**Small, practically unnoticeable differences are already authorized when
they buy substantial performance.** Agents should investigate those options
instead of repeatedly asking whether any divergence is allowed.

Judge differences by what they do, how often they occur, whether they
accumulate, and whether they escape the intended scope. A maximum arithmetic
error is useful for math. A completion/order check may be more useful for a
service. A rendering comparison may need an image and player-facing review.
Choose evidence suited to the change; a formal mathematical error proof is
not a universal prerequisite for HLE.

| Difference | Default treatment |
|---|---|
| Different internal algorithm, temporary state, instruction count or dispatch count | Expected implementation freedom |
| Different internal cycle accounting with compatible game behavior | Allowed; check the affected time/order dependencies |
| Small rendering or numerical difference with no meaningful gameplay effect | Allowed tradeoff when the benefit warrants it; record what was checked |
| Small local error that accumulates into motion, collision, progression or peer drift | Investigate and constrain it; local size alone does not establish acceptability |
| Visible gameplay change, materially different difficulty, missing audio/effects or altered game rules | Outside the minute-difference allowance; fix it or establish an explicitly different feature scope |
| Missing required output, corrupted state, crash or false success | A correctness defect, not an accuracy setting |

Do not hide a known meaningful difference behind "probably nobody notices."
Equally, do not reject a useful implementation because an internal trace or
unused scratch value differs. Explain the observed consequence and its cost.

Exact arithmetic may be the simplest fast implementation. Keep it when it
costs little. Approximate arithmetic is an option, not an obligation; choose
it when measurements and behavior justify it. There is no universal number
of tolerated cycles, pixels or floating-point bits for every subsystem.

## 8. Keep a stable interface without cloning internal state

A useful implementation shape is:

```text
caller -> shared interface/adapter -> implementation selected by the build
                                      HLE: native algorithm / private state
                                      LLE: original low-level execution
```

Only the selected route executes. This diagram is not a runtime dispatcher.
The adapter can be thin or disappear through inlining. Its purpose is to
translate the real caller contract, not to recreate the original machine
inside HLE.

Prefer one implementation owning its private state. Requiring HLE to update
a duplicate LLE device model after every operation recreates work and creates
another opportunity for the two copies to disagree. Materialize only the
state that the selected build's callers actually observe.

Selection may happen during generation, compilation or linking. Ensure all
relevant calls, branches and dispatch entries reach the intended selected
implementation. If guest code enters the middle of a candidate routine,
account for those entries explicitly: adapt them, replace a different
boundary, or narrow the build's supported scope. Do not assume every entry
is an ordinary function call.

Share common adapters and native kernels across games when useful. Keep
game-specific bindings and specialized behavior in appropriate title data or
modules. Reuse is valuable; universal support is not a prerequisite for a
measured improvement in one supported game.

## 9. Maintain the LLE floor

Keep the reference implementation in maintained source with a documented
build configuration. Shared API changes must keep it compiling and preserve
its original behavior. A new HLE-only assumption in a common caller can break
the LLE build even when its source files are untouched.

Complete the LLE foundation for every service being replaced, not only those
with visible HLE bugs. An original-code fixture, expected-output file, external
emulator comparison, or passing HLE test supplies evidence; it does not replace
the project's functioning LLE implementation. Record the source, build selection
and real execution path. Selecting original code that immediately stops at a
missing dependency is not a working LLE floor.

Control time and validation cost by bounding supported behavior, reusing existing
LLE implementations and independent evidence, and testing the shared boundary.
Do not control cost by making LLE optional. The LLE route must perform the real
work within its declared scope, even if slowly. HLE may perform entirely
different work internally while meeting the same caller-visible contract.

Use focused tests or existing evidence to keep the floor functioning as the
interface changes. It need not meet the HLE performance target. Do not make
real-time performance a requirement for retaining the accuracy reference.

The floor may itself contain known inaccuracies. State them. An in-tree LLE
path sharing a flawed device model with HLE cannot independently prove that
model correct. Use original program evidence and independent references when
the question requires them; do not pretend an exact HLE/LLE match proves the
entire machine correct.

HLE observations can identify useful inputs, boundaries and hypotheses for LLE
development. Establish expected LLE behavior from original program evidence,
independent references or hardware; agreement with HLE alone is circular.

Native game saves and emulator savestates are different contracts. Preserve
the game-save behavior required by the product. HLE/LLE savestate portability
is not required: private state and execution boundaries may differ. If a
project supports savestates, identify the build/schema and reject incompatible
states instead of silently misreading them. A developer can reproduce a
scenario in the other build using supported setup or inputs.

## 10. Validate the contract you actually promised

Compare the implementations at meaningful inputs, results and operations.
For exact outputs, compare exactly. For deliberately approximate outputs,
check the declared tolerance or functional outcome. Do not demand that an
HLE trace match every LLE instruction, internal buffer or clock value.

Useful checks include:

- Adapter tests for argument layout, return values, required registers and
  memory effects.
- Focused boundary cases for zero sizes, aliasing, overlap, limits and inputs
  the supported game actually uses.
- Differential input/output fixtures captured from LLE and replayed against
  HLE, where such isolation is practical.
- Completion and ordering checks for callbacks, shared buffers and device
  consumers.
- Gameplay evidence for the affected behavior, including relevant visuals,
  audio, progression or controls.
- Build checks showing the LLE option still selects a working implementation.

Use separate processes, build outputs or a test-only harness for comparisons.
The shipping product does not need to dual-execute. Never call both live
implementations one after another on shared state and call that an isolated
comparison, especially when they have I/O or callbacks.

Full-state co-simulation remains useful for the faithful core and replacements
that promise exact equivalence. It is not the universal acceptance test for
HLE. When approximation changes the execution trajectory, find the first
violation of the required contract; the first permitted difference is not
itself the bug. See [DIFFERENTIAL-COSIMULATION.md](DIFFERENTIAL-COSIMULATION.md).

Respect the project's existing validation budget. This document does not
authorize benchmark matrices, repeated gameplay runs, or every possible
platform/configuration combination. Reuse valid existing evidence and run the
focused checks needed for the change. Report gaps honestly instead of
manufacturing passing gate files.

## 11. Measure the benefit that motivated HLE

Start with a concrete cost or user-facing performance problem. Estimate how
much of the workload the candidate could improve, then measure what it
actually improves. If useful evidence already exists, use it instead of
starting another broad profiling campaign.

Removing instructions is promising evidence, but it is not by itself proof
that the game is faster. Account for adapters, memory copies, synchronization,
GPU readback, cache effects and work moved to another thread. A fast kernel
with an expensive boundary can lose overall.

Distinguish host work per frame, real-time pacing, presented frames and actual
game progress. A changed guest timing model can inflate apparent throughput
without delivering the same amount of useful gameplay. Record enough build,
scenario and metric identity to make the claim understandable.

Favor substantial improvements. Do not spend a large compatibility budget
for an insignificant gain. A valid partial improvement can still be useful;
do not invent a universal percentage threshold or promise a huge speedup
before measuring it. If a particular task requires eliminating a slowdown,
report whether that target was met.

When a candidate loses, revise it or leave the LLE build selection in place
for that component. Record what failed so the next agent does not repeat the
same experiment. Promotion means changing the preferred build configuration
after the evidence supports it.

## 12. Concrete examples

These are design illustrations, not claims of implemented or proven speedups.

| Candidate | Freedom inside HLE | Caller contract to keep |
|---|---|---|
| Matrix/vector operation | Replace guest loops with native integer math or SIMD; evaluate suitable numerical approximations; charge time once | Input/output layout, overlap, values within the promised tolerance, and valid return state |
| Transform and geometry submission | Fuse computation and packet construction; cache unchanged geometry; submit batches to the host GPU | Required scene content, guest-visible outputs and completion behavior |
| Transfer/DMA service | Bulk-copy data or model the transfer at a higher level; replace internal polling and per-word work | Correct data visibility, supported overlap, completion/status and dependency ordering |
| Audio task | Decode/mix a whole buffer with native code instead of executing DSP instructions | Required sample stream, format, pacing, queue behavior and notifications |
| OS/service wrapper | Replace internal lists, loops and register traffic with host-side structures and operations | Return/error values, handles, caller-visible state and callback semantics |
| Repeated pure computation | Cache a result and reuse it | All relevant inputs are represented in the cache key or invalidation rules |

A boss routine that is slow may be a good HLE target. Returning "boss
defeated" without running its required behavior changes the game. Replacing
its expensive geometry or AI computation while preserving the intended
observable result is a legitimate implementation direction.

A wait loop is similar: removing the polling instructions can be useful;
claiming completion before dependent data is ready breaks the interface.
Model the needed completion without paying for every old poll.

## 13. A short implementation record

Keep the useful facts near the code or design document. This is a template,
not a new approval form:

```text
Operation and supported scope:
Caller interface: inputs, outputs, effects, continuation
LLE build selection and reference location:
HLE build selection and implementation location:
Internal work removed or replaced:
Allowed differences and why they are acceptable:
Timing/completion model, if relevant:
Known limitations and unsupported cases:
Focused correctness evidence:
Performance evidence and remaining uncertainty:
Default build choice:
```

Leave irrelevant fields out. Avoid duplicating detailed source-level
documentation in a second registry that will drift. Build metadata should
still identify the selected implementation independently of this prose.

## 14. Common agent mistakes

| Mistake | Required correction |
|---|---|
| "If it is not cycle-exact, we cannot use HLE." | Apply the caller contract and permitted approximation policy. |
| "LLE must also be fast before we can ship HLE." | Keep LLE functioning; HLE exists to address performance. |
| "Both must be linked so we can switch at any moment." | Select at build time. No live migration requirement exists. |
| "Every unknown input must dynamically fall back to LLE." | Define supported scope and failure behavior; no universal runtime fallback requirement exists. |
| "The signature matches, so the replacement is correct." | Check outputs, memory, side effects, continuation and meaningful timing. |
| "HLE may only replace tiny pure math leaves." | Choose the useful, understood boundary, including a whole subsystem. |
| "Any numerical difference needs another approval." | Minute practical differences are already allowed; investigate material changes. |
| "A shared cache/device snapshot must match LLE internally." | Preserve what callers observe; use private HLE state freely. |
| "A per-game implementation is automatically a hack we cannot accept." | A scoped replacement is legitimate when its binding and contract are understood. |
| "The first HLE/LLE trace difference is the bug." | Find the first unacceptable contract difference. |
| "HLE means we can skip an inconvenient required effect." | Implement the effect through the agreed interface. |
| "Keeping LLE means retaining an old branch somewhere." | Maintain an actual buildable, functioning configuration. |

## 15. Adopt this policy without creating competing rules

Link to this document from agent entry points and local optimization guidance.
Replace older rules requiring exact HLE timing, runtime selectors, automatic
fallback or live handoffs. Do not leave two contradictory rules and expect
the next agent to choose correctly.

Keep faithful-core requirements scoped to LLE. Keep deliberate product
enhancements under [ENHANCEMENTS.md](ENHANCEMENTS.md). Runtime mod delivery
under [MODS.md](MODS.md) does not turn HLE/LLE implementation selection into a
runtime setting. An existing project's unrelated debug/backend controls do
not authorize new HLE toggles.

If a local document says "force LLE" or "opt out of HLE," make the mechanism
explicit: **choose the LLE build configuration and rebuild.** The owner
should not have to explain that sentence again.
