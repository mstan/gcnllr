# gcnllr

GameCube engine with a shared native title build, recomp-ui launcher and
packager. Titles supply their original-image identity, data and hook bodies.
Missing native CPU instructions, entries or changed live code continue through
the counted interpreter, then return at a verified native function. Function
ABI 5 publishes the complete register bank and checks each live function;
regenerate DOL and REL sources together. Ordinary player builds contain no
localhost control listener, diagnostic histories or cost rings. Only
`GCNLLR_DEVELOPMENT=ON` compiles TCP controls; selecting coverage QA or private
review packaging alone does not enable them. Control-driven owner reviews use
optimized development builds and cannot be released.
Windows launchers include everything needed to start a prepared title.
The [GameCube Menu title](https://github.com/mstan/gamecube-menu-recomp) owns
the IPL-specific provider hooks and development routes. It uses the same
launcher/build/package entry with original IPL input only; see
[firmware ownership and platform delivery](docs/FIRMWARE.md).

Use `tools/title.py --title PATH/title.json build --disc ORIGINAL.iso --bios
FIRMWARE --work-root WORK --cache SHARED_CACHE`. The engine owns preparation,
source fetching and compilation. Add `--quality release` for optimized output;
`package --work-root WORK --output OUTPUT` stages the title. `add --output NEW`
creates a title from supplied profile data and the engine template. Developer
reviews that need TCP controls add `build --quality release --development` and
use `package --purpose review`. Release packaging rejects development builds
and listener-bearing executables. Review packaging also rejects a legacy TCP
review binary that was not compiled as a development build.

Aurora builds default to the existing GPU-owned display path, independent of
netplay. Explicit eager/reference builds remain available. A function-native
title's declared THP video and frame-wait bindings reach both code generation
and the host build; the title still supplies the checked original call data.
Function-native builds admit generated stack spans once per span by default.

A title declares its tuned host build selections in `title.json`
`build.selections`, by the option names of `tools/recompcore_build.py` with
underscores, for example `{"service_stack": "native-memory", "gx_copies":
"gpu-owned", "gx_frame_packets": true}`. Every recipe forwards all of them;
block-native titles use the options of `tools/native_title.py`. The build
fails on an unknown name, an invalid value or a selection the receipt does not
show as built, and records `selections` (declared and honoured) in the title
receipt. Packaging refuses a runtime whose receipt differs from the current
declaration. Selections never change generated guest code.

The default CMake product is `player`; the maintained LLE floor is explicitly
`-DGCNLLR_PROFILE=lle` (`tools/gcnllr.py build-lle` for its existing CLI).
Native services, compiled guest code and interpreted fallback have distinct
reports. This is not a claim of complete console or title coverage.

Imported licenses and attribution remain in [THIRD_PARTY.md](THIRD_PARTY.md).
No firmware, disc data, generated guest source or native saves are committed.
