# gcnllr

> [!WARNING]
> **Early preview — playtesters wanted**
>
> These games boot and appear to run well, but haven’t been tested from start to finish.
>
> We’re sharing the source to show what gcnllr can do and find early playtesters. Build from source or [join RAID](https://discord.gg/Ad9BwSzctP) to request a playtest build.

[**Watch all 12 games in 21:9**](https://1379.tech/content/media/2026/12/gcnllr-gamecube-preview-3328c6fbda.mp4) · 1 min 39 sec · Includes four linked GBA screens, LAN play and multiplayer.

## Pick a game

Choose a game you know well and tell us how far you get. If something goes wrong, share the build, the last place you saved and the steps that led to the problem in [RAID](https://discord.gg/Ad9BwSzctP).

| [The Legend of Zelda: The Wind Waker](https://github.com/mstan/windwakerrecomp) | [Luigi’s Mansion](https://github.com/mstan/LuigisMansionRecomp) |
|:---:|:---:|
| [![The Legend of Zelda: The Wind Waker](docs/preview/outset.jpg)](https://github.com/mstan/windwakerrecomp) | [![Luigi’s Mansion](docs/preview/luigi.jpg)](https://github.com/mstan/LuigisMansionRecomp) |

| [Pokémon Colosseum](https://github.com/mstan/PokemonColosseumGCNRecomp) | [Mega Man Network Transmission](https://github.com/mstan/MegaManNetworkTransmissionGCNRecomp) |
|:---:|:---:|
| [![Pokémon Colosseum](docs/preview/colosseum.jpg)](https://github.com/mstan/PokemonColosseumGCNRecomp) | [![Mega Man Network Transmission](docs/preview/den.jpg)](https://github.com/mstan/MegaManNetworkTransmissionGCNRecomp) |

| [Pokémon Channel](https://github.com/mstan/PokemonChannelGCNRecomp) | [Mario Kart: Double Dash!!](https://github.com/mstan/MarioKartDoubleDashRecomp) |
|:---:|:---:|
| [![Pokémon Channel](docs/preview/channel.jpg)](https://github.com/mstan/PokemonChannelGCNRecomp) | [![Mario Kart: Double Dash!!](docs/preview/kart.jpg)](https://github.com/mstan/MarioKartDoubleDashRecomp) |

- [The Legend of Zelda: Four Swords Adventures](https://github.com/mstan/FourSwordsAdventuresRecomp)
- [Mega Man X: Command Mission](https://github.com/mstan/MegamanXCommandMissionGCNRecomp)
- [Metroid Prime](https://github.com/mstan/MetroidPrimeGCNRecomp)
- [Metroid Prime 2: Echoes](https://github.com/mstan/MetroidPrime2EchoesGCNRecomp)
- [Super Smash Bros. Melee](https://github.com/mstan/meleerecomp)
- [Super Mario Sunshine](https://github.com/mstan/SuperMarioSunshineRecomp)

[Download GameCube Menu for Windows](https://github.com/mstan/gamecube-menu-recomp) to explore the system menu with your own IPL.

## How it works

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

Choose a GameCube ISO, GCM, sparse CISO, GCZ, WIA, RVZ or NKit image in the
launcher. The pinned recomp-image-core reads every format and identifies it by
content, not file name; an NKit image is restored to its original disc and,
when first chosen, checked once against the CRC32 NKit recorded ("Verifying
disc…"); the result is remembered for the unchanged file. Play reads full-size raw images in
place. It expands other images locally into the profile's `disc-cache` folder,
using about 1.46 GB per image. The original stays unchanged. You can remove
cached ISOs with the game closed.

The build still requires the verified original disc. It records a second
SHA-256 over the boot area, apploader, executable, file table and every file.
This lets Play accept scrubbed images and converted ISOs with different padding
when the layout and all game data still match. A different revision, missing
file or repacked file table fails validation. Netplay and recordings retain
the exact mounted image hash.

## Local LAN and virtual Broadband Adapters

In **Mario Kart: Double Dash!!**, turn on **Mods → Local LAN** to link
two GameCubes on one PC for up to eight players. Assign P1 and P5 first.
Hover over **GameCubes** for port assignments. The launcher lists missing
controllers before Play. Choose a monitor and audio output for each window.
Development builds also offer three to eight consoles for testing.

![Two local GameCube windows at the Double Dash LAN menu](docs/screenshots/double-dash-lan.png)

The shared runtime gives each console a virtual EXI Broadband Adapter, a
distinct network identity and its own memory card files. It passes packets
over a direct cable for two consoles or a virtual hub for larger groups.
All consoles exchange packets at video field boundaries. The game handles
discovery and racing. The link stays on the PC and needs no physical
adapter, network driver or external server.

Titles declare the `title.local-lan` mod and supply their own menu hooks.
The optional `application.lan_karts` limit enables split-screen and Co-op
layouts. Set `application.lan_public_consoles` to limit the console counts
offered in player builds while keeping larger layouts available for development.
The shared engine and recomp-ui handle port mapping, output routing and
session startup. With the mod off, the ordinary single
console starts without an adapter.

## Building a title

[Download the Windows x64 compiler](https://github.com/mstan/gcnllr/releases/download/v0.1.0-preview.1/gcnllr-compiler-Windows-x64.zip) to generate C from a GameCube DOL. Run `.\dolrecomp.exe --help` in PowerShell for options. To build a playable game, use the title project and the steps below.

Yaz0-compressed RELs, linked client archives, LZ10 expansion and VPK0 reader downloads use the pinned
[compression core](https://github.com/RetroPortingToolKit/recomp-compression-core).
Install stable Rust and Cargo on the build host and initialize submodules
recursively. Title generation builds the decoder in the work directory.
The launcher and package carry the compiled library, binding and MIT notice.
Players do not need Rust.

Use `tools/title.py --title PATH/title.json build --disc ORIGINAL.iso
--work-root WORK --cache SHARED_CACHE`. The engine owns preparation,
source fetching and compilation. Add `--quality release` for optimized output;
`package --work-root WORK --output OUTPUT` stages the title. `add --output NEW`
creates a title from supplied profile data and the engine template. Developer
reviews that need TCP controls add `build --quality release --development` and
use `package --purpose review`. Release packaging rejects development builds
and listener-bearing executables. Review packaging also rejects a legacy TCP
review binary that was not compiled as a development build.

Disc titles use HLE boot by default. The player chooses only a game image.
The engine sets up console memory, time and hardware, then runs the disc's
apploader. The GameCube Menu and original startup animation require the
original IPL provider. For a developer build use `--boot ipl --bios FIRMWARE`.
To require the IPL for a title's releases, set `build.boot` to `"ipl"` in
`title.json` and supply the firmware at build time. The launcher will require
the matching image. See [firmware](docs/FIRMWARE.md).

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

For original IPL builds, `firmware_cpu: "module"` also builds the BIOS CPU module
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

---

<p align="center">
  <sub><b>R.A.I.D. — Retro AI Development</b> · a Discord for AI-assisted retro reverse-engineering, decomp &amp; recomp</sub>
</p>

<p align="center">
  <a href="https://discord.gg/Ad9BwSzctP"><img src=".github/raid-discord.png" alt="Join the Retro AI Development (R.A.I.D.) Discord" width="200"></a>
</p>
