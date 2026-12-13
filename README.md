# gcnllr

GameCube engine with a shared native title build, recomp-ui launcher and
packager. Titles supply their original-image identity, data and hook bodies.
Missing native CPU instructions, entries or changed live code continue through
the counted interpreter, then return at the next verified native function entry
or call-return point. Function ABI 6 publishes the complete register bank at
calls and system operations, resumes threads, exception returns and frame waits
natively at call-return points, delivers the SDK's lazy FP-unavailable
exception natively and checks each live function; regenerate DOL and REL
sources together. Each newly interpreted address prints one
`[system-interpreter] first interpreted entry` line and is appended to the
session's `interpreter.jsonl` in every build. The generated-code selection
`native_instruction_state` (title `build.selections`, or `build --selection
native_instruction_state=true` for one build) restores per-instruction
continuation state; it is off by default because it costs native speed. Ordinary player builds contain no
localhost control listener or diagnostic histories. A bounded hitch-event and
per-field cost record is always active and saved in the session at exit. Only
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

Aurora builds default to GPU-owned display and texture copies (`gx_copies:
"gpu-owned"`), independent of netplay, unless another selection requires eager
copies (software graphics, direct display copies, game checkpoints). Explicit
`gpu-owned-display`, eager and other copy providers remain available, and the
receipts record the effective copy mode and whether it was the default. A
function-native title's declared THP video and frame-wait bindings reach both code generation
and the host build; the title still supplies the checked original call data.
Function-native builds admit generated stack spans once per span by default.

A title declares its tuned host build selections in `title.json`
`build.selections`, by the option names of `tools/recompcore_build.py` with
underscores, for example `{"service_stack": "native-memory", "gx_copies":
"gpu-owned", "gx_frame_packets": true}`. Every recipe forwards all of them;
block-native titles use the options of `tools/native_title.py`. The build
fails on an unknown name, an invalid value or a selection the receipt does not
show as built, and records `selections` (declared and honoured, plus
`resolved.gx_copies`: the effective copy mode and whether it was declared,
overridden or the engine default) in the title receipt. Packaging refuses a
runtime whose receipt differs from the current declaration. Selections never change generated guest code.

`firmware_cpu: "module"` also builds the BIOS CPU module
(`tools/firmware_cpu_build.py`) with the same native toolchain as the host,
MinGW-w64 GCC on Windows. `firmware_blocks` selects its block provider;
`firmware_services: "module-native"` adds the local SDK/GX service group and
`"native-gx-inline"` the inline GX callers. The receipt names the module, the
package ships it, and the build fails if the module differs from those
selections. A module is reused only while all of its recorded inputs match.
The module compiles the complete firmware generation: stage two and exception
vectors from a real reset boot. The title build derives it from the player's
own IPL. The reference machine (`tools/reference_build.py`) runs that reset
headlessly, with no window, audio device, controller or network. It runs once
to the BS1-to-BS2 handoff and once until the firmware installs its system-call
vector. Each run ends on that condition and fails if the condition is not met
within its guest-block ceiling. The capture needs `dsp_rom.bin` and
`dsp_coef.bin` beside `ipl.bin`, because the reference machine runs the real
DSP. It is cached by IPL hash, recorded under `firmware_capture` in the title
receipt and never committed.

The default CMake product is `player`; the maintained LLE floor is explicitly
`-DGCNLLR_PROFILE=lle` (`tools/gcnllr.py build-lle` for its existing CLI).
Native services, compiled guest code and interpreted fallback have distinct
reports. This is not a claim of complete console or title coverage.

Imported licenses and attribution remain in [THIRD_PARTY.md](THIRD_PARTY.md).
No firmware, disc data, generated guest source or native saves are committed.
