# Implementation status

Tracked centrally as `beads-dvy.1.1`, under `beads-dvy.1` / GameCube `beads-dvy`.
This file distinguishes actual local evidence from intended capability.

## Local checks, 2026-10-23

| Check | Result | Evidence / limit |
|---|---|---|
| Fresh repository and source-only donor layout | Passed | Old source repositories preserved; exact donor pins retained |
| ROM-free compiler/device/bootstrap suite | Passed | Windows 36/36 (8.57s); Linux 36/36 (13.03s), including guest-PC namespace, vector content verification and bounded silent PCM capture |
| Cold BS1 compilation without old generated source | Passed | Recompiled only supplied firmware's BS1 body |
| Actual reset/BS1 EXI DMA vs offline descramble | Passed | Both CRC32 `6C7F77B0`; byte comparison of `0x16FFE0` bytes passed |
| Real stage-two execution installs syscall handler | Passed | Bootstrap interpreter ran actual loaded code; valid captured syscall vector |
| Real IPL cube/menu pixels and input | Passed, bounded | Actual screenshots and advancing CPU/XFB publications; DOWN rotates to card face, A opens actual card manager |
| Strict static Gekko IPL/menu/card route | Passed, bounded | Real reset through menu and actual card formatting: zero Gekko interpreter instructions and zero native misses; 386M+ dispatches observed |
| Separate reference host build/run | Passed, bounded | Current strict reference executable also reaches actual IPL menu; 102M+ dispatches and 1,200+ framebuffer generations, zero interpreter instructions/misses |
| Upstream Aurora display ABI/GPU/lifecycle | Passed, bounded | Actual Vulkan GPU black/white/red readback plus clean shutdown/unload; not a GX device HLE or game-performance claim |
| Aurora host on actual real-IPL route | Passed, bounded | Real XFBs submitted through the native ABI; menu input, 2,800+ actual host draws and clean shutdown |
| Native donor dependency/source identity | Passed | Pinned BlueWake/RecompCore/DolRecomp; generated composite digest verified by donor |
| Native Wind Waker comparison route | Passed, bounded | Rendered Outset Island, player movement and opening completion; 23,000 retraces, 151.828 seconds, unpaced and interpolation off; audio/endurance remain unqualified |
| Card formatting and restart persistence | Passed, bounded | Actual guest reports formatted; 16MiB image validates with zero entries; cold restart opens it with 2,043 blocks free and zero Gekko fallback |
| Real IPL/DI/apploader/title transition | Passed in coverage build | Real retail apploader reaches native DOL entry `0x80003140` after live-byte verification; actual Wind Waker title screenshot, with visible renderer defects |
| Strict native BIOS/apploader/DOL entry | Passed prefix | Real retail boot activates native DOL entry with zero interpreter instructions; guest-installed IPL/title handlers and boot callbacks use content-verified native code |
| Strict native Wind Waker title route | Failed gate | Expanded modules still stop at uncompiled REL code `0x80F091B4`, before interpreter execution; complete REL binding/coverage remains open |
| Silent real-DSP PCM capture | Passed, bounded | Stereo s16, 32kHz, 960,000 frames; nonzero signal and valid WAV; speaker device disabled; fidelity unverified |
| Ten-minute Wind Waker graphics/audio/save route | Unverified | Requires rendered gameplay and persistence evidence |
| Independent Dolphin/pureikyubu comparison | Unverified | Shared source ancestry must be disclosed |
| Linux ROM-free compiler/device tests | Passed | GCC portable build and 36/36 CTest checks, 13.03 seconds |
| Linux full IPL host | Unverified | Imported reference host still has Windows-specific execution/diagnostic code |

## Architecture clarification

The owner's latest instruction fixes the primary direction: native/static CPU,
real BIOS/reset boot, upstream Aurora preferred, and HLE opt-in at build time.
BlueWake is now named `windwaker-comparison`; it is retained as a separate
comparison/donor build, not as the machine architecture. The additional
`bios-aurora` target uses that same native firmware/device execution with an
upstream-Aurora display/input adapter at a fixed C ABI. It does not yet claim
whole-GX HLE or a performance improvement. Its display/input boundary has been
qualified on the exercised IPL route; whole-game replacement contracts remain
open. The current CPU emitter is the salvaged DolRecomp component, not a newly
implemented compiler or an adopted ModernGekko runtime.

Evidence directories under the work root include `sessions/aurora-static-menu2`
(strict menu, card format, PCM), `sessions/aurora-card-reload` (cold card reload,
then the expected strict apploader stop), `sessions/aurora-disc-discovery`
(explicit coverage BIOS-to-title route), and `sessions/donor-rendered2`
(actual donor Outset captures and logs). The donor writes PPM data even when
given a `.png` filename; the `*-view.png` files are verified format conversions.

Bulk build/evidence root for this session:
`G:/Temp/Codex/gcnllr`. The reference logs are in `reference/logs`; native
builder logs are in `native/logs`. Generated firmware and game artifacts are
private and are not committed.

No source was published, no upstream message was sent, and no release artifact
was distributed. This is not an exhaustive hardware or full-game acceptance
claim. The unavailable additional sonsegajp siblings remain an unverified donor
lead rather than implemented multi-title support.
