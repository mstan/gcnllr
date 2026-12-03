# Original firmware and optional title providers

The engine owns reset, original IPL loading and descrambling, compiled
firmware generation, CPU storage, native module loading and counted fallback.
Normal disc titles and the IPL-only title share these mechanisms.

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
