# G01: native graphics preparation and submission

Status, 2026-10-31: active, **latest first-stage ABBA is neutral/inconclusive**. No G01
provider is promoted, no optimization PR is ready, and the overall full-speed
or headroom goal is not met. Accepted framework f07/title8a/build504 remain
the defaults and controls. BIOS acceptance is unchanged; G05 stays queued.

## Prepared and built first stage

The existing native matrix/vector/J3D/skinning helpers genuinely execute
millions of calls. The missing optional donor path examined here is a separate
group of 35 SDK/J3D graphics operations: local CPU registers, bounded RAM undo
and batched FIFO publication. This replaces repeated instruction/context and
store work across each operation. It still emits FIFO bytes; broader typed
graphics-job integration and removal of encoding/decoding remain G01 work.

The pinned optional generator predates current behaviour-timing leaders,
lean-deadline access forms, address-qualified boundary permissions and inline
GPR frames. A private lowering adapter handles those forms without changing
the original compiled reference bodies or manufacturing the older forced-zero
observation suffix. Generated guest bodies remain private artifacts; addresses,
ranges and original-source fingerprints belong to title-package metadata.

Independent source review found and root fixed three concrete problems before
any runtime test: a 1024-byte admission bound against a 256-byte FIFO batch,
possible callbacks while RAM was speculative, and lost FIFO-alias precedence.
The corrected transaction checks actual capacity before its sole commit,
declines/undoes before CPU publication if it would flush, requires callback-free
simple address permissions without verification callbacks, and rejects aliased
FIFO spans. Pending ownership, aliases, journals, budgets and unsupported cases
retain the original native body, not interpreter fallback.

Private H/g01-558 contains all 35 generated operations and five hooked chunk
copies with input/output identities and frozen preparer. H/g01-559 builds them,
the kernel and teardown report through the original compiler/link recipes,
reusing unaffected BIOS/DOL/REL objects. Actual compile dependencies and private
Ninja bookkeeping are recorded; control binaries and Ninja metadata are
unchanged. This is an incremental prototype, not cold-producer qualification.
Candidate CPU SHA256:
`ae4fdf1b1a88af05601de6d37125e80e5c7037a7d3e98abf03128cff50b68d61`.

## One bounded built comparison

GZLE01, one local timing lease, same host/settings/card/controller route,
rendered and unpaced with audio emulation enabled and output muted:

| G01-560 | Control504 | Prototype559 |
| --- | ---: | ---: |
| Game updates/sec | 28.9953 | 29.9321 |
| Process CPU ms/update | 35.5421 | 33.9531 |
| Host CPU busy | 18.56% | 15.47% |
| Guest cycles/update | 16,195,428 | 16,201,722 |
| PCM frames/update | 1,066.36 | 1,066.74 |
| Timed audio underrun requests | 165 | 29 |

Apparent throughput +3.23% and CPU cost -4.47% are a provisional lead, not a
proven causal gain: candidate host load was lower. No repeat matrix was run.
The candidate actually executes 16,956,233 native transactions over its complete
process lifetime, across 29 of 35 entries, with 822,984 declines and 4,121,264
skips to original native bodies. Counts are not timed-interval-only metrics.
Both real reset/IPL/apploader/DOL/live-REL/card-load/gameplay routes exit
successfully with zero CPU/DSP interpreter execution, misses or unsupported
operations. Source and copied cards retain the expected SHA256. Frames and
state/cycle/draw/XFB counters advance. Native 30 Hz endurance, 39 Hz headroom,
steady-state clean audio and current-candidate save/reload remain unproven.

Checkpoint images differ after movement, with slight player/camera divergence;
these runs do not prove exact reference equivalence. Inspect original/native
operation outcomes directly rather than treating a recognizable picture or
zero native misses as a correctness pass. The donor has a focused
`tests/native_gx_test.c` harness accepting a bounded cases-per-function argument
and zero benchmark calls. Adapt its current ABI/permission setup and the new
ownership/admission cases proportionately; do not run its default large stress
or microbenchmark matrix before selecting a useful package.

## Evidence and next action

H is `G:/Temp/Codex/gcnllr/diagnostics/services356-critical-path`.
H/g01-560/analysis.json and report snapshots retain machine-readable samples,
actual provider reports, source/binary identities and frame observations.
H/g01-ab560.py and its job/pool receipt record exact workload/capacity. Its
post-run parser initially matched the renderer's separate native-gx line; the
validator repaired analysis from retained logs without rerunning either arm.
Build/provenance inputs are H/g01-559 and H/g01-build559-pool.json. Prepared
manifest SHA256 is
`f54ca16525e9eca9f5fceabcb057c221a2c1a1cf57137f0e52658ed6c468ecdf`.

The bounded original/native fixture562 completes 2,240 cases: 1,290 exact
CPU/RAM/FIFO comparisons and 950 unchanged declines, zero mismatches. Positive
native coverage is 34/35 operations. J3DGDSetFog originally always declined
because a precise external compiler-ABI save tail was missing. Corrected564
recognizes its actual instruction shape. Fog-only fixture565 is prepared but
has not built or run: build reservations were denied by an active timing lease.
Thirty additional compiled guard assertions passed actual FIFO capacity/undo,
callback restrictions, aliases, pending ownership and overlapping-store undo.

Normal integration is now implemented, not runtime-qualified:
`native_title.py --graphics-operations PLAN` forwards an exact title-owned plan
and verified DOL identity into `native_dol.py`. The DOL receipt owns private
generation/hooks; `native_rels.py` verifies that same catalog and attaches the
kernel to ordinary title/shared-firmware builds. Omit the plan for original
native bodies without the extra kernel. Defaults are unchanged. Independent
review found an overly broad ABI-tail recognizer; full-fragment recognition
now rejects extra architectural effects and precharge. Seven owned synthetic
generation/provenance/rejection tests pass; actual generic output573 matches
all four corrected564 kernel/runtime/list/C files byte-for-byte. Subsequent
license-notice edits require a fresh adapter receipt, not new runtime claims.

Full normal-adapter/CPU build job572 is prepared from the attested original
prepared-source snapshot (760 files, about1.46GiB, no old object reuse). It is
not cold translation. Its first reservation was denied; zero jobs launched,
so it is not built or tested. Keep prepared, built, tested and accepted states
distinct. Next: obtain the pending focused fixture/full build results, then
the cooperating graphics-job boundary and actual matched rendered comparison.
Do not inherit prototype timing as a full-build result or declare G01 complete
from this FIFO front-end step. Preserve the independent serial validation gate
and owner saves. Continue useful preparation when test capacity is unavailable.

Tracking: beads-dvy.1.6 under gcnllr, related to campaign beads-2wy8.1.
No NEXT_ITEM has been issued. Retain current private evidence outside delivery
folders. Failed preparation directories g01-548 through g01-556 contain only
agent-created copies and are cleanup candidates after preserving their small
failure records; never remove the accepted controls, saves or current evidence.

## Owned-host boundary candidate (work ahead)

Full normal build572 is now running after its DOL/REL adapters completed;
continue the same live process rather than restarting it. While it compiles,
bounded source audit581 found that five graphics chunks retain202 unconverted
call forms (101 unique sites,17 targets) because the donor compiler scanned
addresses from BlueWake's old host. The selected machine already exports
positive callback-free v3 permission for verified main code and an
address-independent event boundary. The old lexical watch set is unnecessarily
restrictive under that selected contract. This is an opportunity count, not
dynamic coverage or a measured gain.

Private580 uses positive host permission for SDK internal boundaries while
retaining quiet/event/deadline/depth, callback-mode and memory guards. Private
584 recovers those five chunks' calls with positive site/callee permission,
original native decline, and return-PC plus caller-SP checks before local
continuation. The validator required the SP check because some targets can
switch guest threads. Actual frozen584 templates pass34 synthetic assertions.
580 passes one exact original/native disabled-fog case through a deliberately
watched but positively permitted original helper. Enabled fog declines unchanged;
its native eligibility is unverified. Remaining permission negatives are queued
in the corrected580-v2 fixture, not counted as passing.

Prepared incremental build588 uses accepted504 compiler/link recipes, rebuilding
the five chunks, owned-permission kernel and reporting glue. It leaves all
controls and their Ninja metadata unchanged and records every reused leaf. This
supports early performance selection; it does not replace normal-workflow
qualification. Its first reservation was denied by active timing work
(GPU93%,7% remaining), with zero jobs launched. Prepared ABBA589 compares this
combined package against504; it is unrun. An aggregate lifetime admission counter
will establish actual recovered-call use, without claiming timed-only counts.
Do not impose an idle-machine requirement: reserve measured capacity and record
competing load, including the full build if the pool permits coexistence.

Evidence: H/g01-validator-585-summary.json, g01-direct581.json,
g01-580/preparation.json, g01-584/preparation.json, g01-build588-job.json,
g01-build588-pool.json and g01-ab589-job.json. Framework source checkpoint
f996d50 and title24258a7 are pushed on private G01 branches; accepted defaults
and the title's framework pin remain unchanged. These boundary candidates are
private, unpromoted preparation, with no optimization PR or runtime gain claim.

## Current built candidates, 2026-10-31

Full build572 completed all929 compile/link actions. Its CPU module SHA256 is
`64be4be0c345f64f9a04d492fed57455ee3200b12a4d35f1d890536d80933b98`.
Receipt H/g01-fullbuild596.json verifies346 binary, producer, tool and firmware
input identities with zero mismatches. This is the conservative transaction
provider through the normal adapters, built from original prepared sources;
translation was not rerun and no old object was reused. Runtime qualification
is still pending.

The separate combined owned-host/call-recovery prototype593 also built:
CPU SHA256
`2b11b47ce7616d54c488b520a8c1123e2ceda0a6e1566de022db1859a0b4d69a`.
It rebuilds five graphics chunks, the kernel and report glue against frozen504
compiler/link recipes and immutable remaining objects. Actual dependency
records cover1024 leaf inputs. This is an incremental private experiment,
not the normal-build result or a promoted provider.

The first rendered comparison594 stopped before any game launch: its preflight
incorrectly required the historical504 Python build producer to match today's
worktree. Corrected595 records that one historical producer's drift while
strictly checking the frozen parent receipt, binaries, recipes, reused objects,
actual compiler dependencies, tools and firmware. Its preflight passes; no
compiled input exception is allowed. Both arms use guest endpoint sampling,
external host1Hz telemetry and the full presentation log. Earlier560 results
with guest1Hz observation are not matched controls for this mode.

ABBA595 has now completed; final permission fixture580-v3 remains unrun. No
default change, framework pin promotion or NEXT_ITEM handoff is implied.

## Completed matched rendered comparison595

One granted local lease ran A-B-B-A using the same host executable, real
reset/IPL/apploader/native-card-load/Outset/controller route,25-second unpaced
rendered intervals, audio emulation enabled and muted output. Both arms used
guest endpoint counters and external1Hz host observations.

| Arm | Game updates/sec | Process CPU ms/update | Host CPU busy | Audio underrun requests |
| --- | ---: | ---: | ---: | ---: |
| A1, accepted504 | 18.1296 | 57.1546 | 65.25% | 1082 |
| B1, combined593 | 18.3074 | 55.9050 | 66.11% | 1084 |
| B2, combined593 | 18.1073 | 56.8244 | 66.78% | 1086 |
| A2, accepted504 | 17.9546 | 57.5676 | 67.82% | 1083 |

Means are18.0421 versus18.2073 updates/sec, about+0.92% throughput and-1.74%
CPU cost. Paired throughput ratios are1.0098 and1.0085; CPU-cost ratios are
0.9781 and0.9871. These small results under varying competing load are
**neutral/inconclusive**, not a qualified performance win. They do not establish
normal30Hz,39Hz headroom or clean audio. Earlier quieter560 figures are not
matched baselines for this host load and observer mode.

All four routes complete with zero CPU/DSP interpreter execution, native misses
or unsupported operations. Guest cycles/update remain about16.19-16.23million;
PCM/update remains about1,066-1,069 frames. No stretched pushes or dropped PCM
frames are reported. Original and copied cards retain their expected SHA256;
this is read-only card-load evidence, not a new save/reload check. B1/B2 record
558,920/556,111 recovered-call admissions over their entire process lifetimes
and positive native SDK work. Six previously absent hot-operation paths still
mostly decline/skip; do not assume removing the old watch set made them native.

Actual4000-field A1/B1 framebuffer captures show Link on the same Outset beach,
with terrain, textures, water and HUD present. Clouds/animation differ, so this
is a bounded visual observation rather than exact reference equivalence.
H/g01-595-benchmark/analysis606.json retains raw per-arm metrics, guest progress,
host presentation intervals and paired comparisons; the QA session directories
retain actual framebuffers, frame CSVs and execution/audio logs. Pool receipt
H/g01-ab595-pool.json and incremental593 proofs retain host/binary identities.

## Completed attribution616 and next implementation scope

The corrected route-only616 diagnostic now completes under the granted621
local lease. It samples the actual593 CPU module for10.0148 seconds after the
real boot/controller route, with650 main-thread samples and zero CPU/DSP
interpreter execution or native misses on the bounded route. This diagnostic
uses brief thread suspension; it cannot qualify throughput, pacing or audio.

| Location | Samples | Share of all samples |
| --- | ---: | ---: |
| CPU module, generated chunks | 343 | 52.8% |
| CPU module, native kernels/helpers | 110 | 16.9% |
| CPU module, dispatch | 30 | 4.6% |
| Host executable, unresolved internal functions | 72 | 11.1% |
| Native graphics library | 27 | 4.2% |
| Other libraries | 68 | 10.5% |

The largest stored-guest-PC function group has17 samples (2.6% of all samples).
Search/filter, collision, compiler-ABI helpers, matrix work and J3D rendering
are distributed across the profile. Stored PC can lag within prepaid native
blocks/calls; native map attribution is nearest-symbol, not instruction-level
or inclusive cost. Do not attribute the entire host group to scheduling or
claim that memory guards explain the entire generated-code group. Existing
native math/vector/J3D/skinning providers already run; they are not all disabled.

Evidence: private H/g01-profile623.json and its reproducible analysis script;
actual BASE/sessions/g01-profile616/native-profile.json, route result, logs and
source/map/binary identities; H/g01-profile616-retry621-pool.json. Here BASE is
`G:/Temp/Codex/gcnllr-ww504`. The earlier598/607 attempts did not produce this
profile;616 fixed both minimum-interval and route-only selection before launch.

The SDK-only admission package remains neutral/unpromoted. Do not repeat it or
expand its correctness campaign to manufacture a win. The full typed graphics
job/FIFO-removal boundary remains open; assess wider execution/service ownership
against the CPU-heavy evidence. Under the resumed solo goal, end further SDK
admission tuning. S01's coherent private video/audio/GPU package was then
[measured separately](S01-ASSESSMENT.md) and also established no useful gain,
despite53% fewer turns. The next serial assessment is
[native CPU/MEM1 dataflow](M02-ASSESSMENT.md). G01's full typed-job work stays
open/deferred, not rejected by association with this narrow candidate. No
default promotion or qualified G01 adoption is implied.
