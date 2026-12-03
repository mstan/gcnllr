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

The application-local Python runtime is currently qualified for Windows x64.
The launcher never resolves Python from the player's PATH. Linux/macOS
application-local interpreter staging and player archive dependency closure
have not been implemented or qualified, so player packaging refuses those
platforms. This limitation concerns release delivery, not an architectural
inability to bundle Python. Wii's player launcher and backup extraction are
native and have no runtime Python dependency.
