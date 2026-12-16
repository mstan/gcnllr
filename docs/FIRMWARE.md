# GameCube boot providers

Disc titles default to `build.boot = "hle"`. Building, packaging and playing
this version require no IPL or DSP dump. It starts with the selected disc,
initializes CPU registers, low memory, the drive and the guest clock, then
runs the disc's compiled apploader through its entry, init, read and close
callbacks. Reads use the mounted drive with the normal memory write
notifications. The loader chooses where to place the files and returns the
game entry. No captured firmware state is used.

The same serial ports and linked handhelds, card devices, settings and clock
remain attached. Local disc-only boots sample host-local time even with
existing SRAM, retaining the saved time bias. Recordings restore their own
clock and media. Network sessions keep the agreed epoch. EXI reads for the
Western and Japanese fonts use the licensed replacements in
[THIRD_PARTY.md](../THIRD_PARTY.md). Other IPL data and the system menu
are unavailable in this build.

Select `--boot ipl --bios FIRMWARE` for a local build with the original
reset sequence. To require it in a release, set `"boot": "ipl"` under
`build` in the title manifest and supply the matching original input.
Only this provider uses the `firmware_*` CPU and service settings. HLE
receipts identify inactive IPL choices separately. The original provider
retains firmware compilation, original fonts, the launcher picker and
`--show-bios`. Boot provider selection is fixed when compiling.

## GameCube Menu

`title.json` can select `input.kind = "ipl"` and the `firmware-native` recipe.
The shared entry derives its compiled firmware from the original IPL. Its
launcher uses one IPL picker and the normal Play action. HLE audio needs no
DSP ROM/coefficient siblings. An explicitly selected DSP LLE/AOT development
floor retains its own original input requirements.

Concrete IPL SDK/GX/font/math/wait provider bodies, route checks and BIOS
history belong to [GameCube Menu](https://github.com/mstan/gamecube-menu-recomp).
An optional `build.firmware_providers` directory in a title manifest declares
those hook inputs; generic CPU/module compilation remains here. Normal game
builds do not import or hash those providers. A selected provider is included
in the build's source identity and supplied to the shared CMake targets.

The application-local Python runtime has a previous Windows x64 Play check.
A Windows launcher never resolves Python from the player's PATH; an unpackaged
Linux/macOS tree still uses the host `python3` until the runtime is staged there. Linux/macOS
application-local interpreter staging and player archive dependency closure
have not been implemented or qualified, so player packaging refuses those
platforms. This limitation concerns release delivery, not an architectural
inability to bundle Python. A pinned portable-runtime staging experiment
failed the new archive path check: upstream frozen code contains drive-path
examples. The existing Windows Python and graphics libraries also contain
their vendors' source/build paths. Current strict archive qualification remains
open, separately from runtime startup. Wii's player launcher and backup
extraction are native and have no runtime Python dependency.

Player staging copies only the launcher's runtime imports. Build and QA tools
are excluded, installed toolchain paths are not added during player launch,
and the local interpreter enters through an isolated common bootstrap.
