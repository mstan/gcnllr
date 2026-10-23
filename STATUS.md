# Implementation status

Tracked centrally as `beads-dvy.1.1`, under `beads-dvy.1` / GameCube `beads-dvy`.
This file distinguishes actual local evidence from intended capability.

## Local checks, 2026-10-23

| Check | Result | Evidence / limit |
|---|---|---|
| Fresh repository and source-only donor layout | Passed | Old source repositories preserved; exact donor pins retained |
| ROM-free compiler/device/bootstrap suite | Passed | 32/32 CTest tests, 11.27 seconds, Windows x64 MinGW GCC 15.2 |
| Cold BS1 compilation without old generated source | Passed | Recompiled only supplied firmware's BS1 body |
| Actual reset/BS1 EXI DMA vs offline descramble | Passed | Both CRC32 `6C7F77B0`; byte comparison of `0x16FFE0` bytes passed |
| Real stage-two execution installs syscall handler | Passed | Bootstrap interpreter ran actual loaded code; valid captured syscall vector |
| Complete native IPL/menu build | In progress | Generated from the above executed code/handlers; menu pixels not yet checked |
| Native donor dependency/source identity | Passed | Pinned BlueWake/RecompCore/DolRecomp; generated composite digest verified by donor |
| Native Wind Waker build and route | In progress | New local source build; no local performance claim |
| Full menu navigation/card/disc transition | Unverified | Requires actual route evidence |
| Ten-minute Wind Waker graphics/audio/save route | Unverified | Requires rendered gameplay and persistence evidence |
| Independent Dolphin/pureikyubu comparison | Unverified | Shared source ancestry must be disclosed |
| Linux build and portable IPL host | Unverified | Imported reference host is currently Windows-specific |

## Architecture clarification

The owner's latest instruction fixes the primary direction: native/static CPU,
real BIOS/reset boot, upstream Aurora preferred, and HLE opt-in at build time.
BlueWake is now named `windwaker-comparison`; it is retained as a separate
comparison/donor build, not as the machine architecture. The additional
`bios-aurora` target uses that same native firmware/device execution with an
upstream-Aurora display/input adapter at a fixed C ABI. It does not yet claim
whole-GX HLE or a performance improvement. Its build/qualification is ongoing.

Bulk build/evidence root for this session:
`G:/Temp/Codex/gcnllr`. The reference logs are in `reference/logs`; native
builder logs are in `native/logs`. Generated firmware and game artifacts are
private and are not committed.

No source was published, no upstream message was sent, and no release artifact
was distributed. This is not an exhaustive hardware or full-game acceptance
claim. The unavailable additional sonsegajp siblings remain an unverified donor
lead rather than implemented multi-title support.
