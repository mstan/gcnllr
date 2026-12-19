# gcnllr

gcnllr is a GameCube recompiler. It turns each supported game into a native
PC app, with a shared launcher and runtime across all twelve projects.

[**Watch all 12 games in 21:9 on YouTube**](https://youtu.be/uAEtUXGulQ0) · [GBA link cable](#game-boy-advance-link-cable) · [Local LAN](#local-lan-and-virtual-broadband-adapters) · [Games](#pick-a-game) · [Build a title](#building-a-title)

## Game Boy Advance link cable

In [Four Swords Adventures](https://github.com/mstan/FourSwordsAdventuresRecomp),
all four players share the overworld. Walk into a cave and your Link moves to
your own Game Boy Advance (GBA) screen while everyone else can keep playing
outside. Resize each of the five windows independently.

![Four players at Lake Hylia with the shared overworld and all four GBA screens visible](docs/preview/four-swords-link.jpg)

The GameCube disc contains the program that the original game sends down
the link cable. [gbarecomp](https://github.com/mstan/gbarecomp) statically
recompiles its ARM code while gcnllr handles the GameCube’s PowerPC code.
A virtual link cable connects the two native programs. Four Swords can run
up to four handhelds without a separate GBA cartridge.

| [The Wind Waker](https://github.com/mstan/windwakerrecomp#tingle-tuner) | [Mega Man X: Command Mission](https://github.com/mstan/MegamanXCommandMissionGCNRecomp) |
|:---|:---|
| ![The Tingle Tuner map beside Link on Outset Island](docs/preview/tingle-tuner.jpg) | ![The linked Treasure Radar alongside the main game](docs/preview/treasure-radar.jpg) |
| Set Player 2 to **Game Boy Advance** and call Tingle. A second player can follow Link on the Tingle Tuner map. | After Chapter 3, choose **Treasure Radar** in the camp menu to track hidden items on the handheld. |

[Pokémon Colosseum](https://github.com/mstan/PokemonColosseumGCNRecomp)
can bring your own party into battle. Supply a supported GBA Pokémon game
and save for each linked player.

![Pokémon Colosseum with linked Game Boy Advance screens](docs/preview/colosseum-link.jpg)

[Pokémon Channel](https://github.com/mstan/PokemonChannelGCNRecomp#e-reader)
uses the same link for the **e-Reader**. Set Player 2 to **e-Reader** to
bring scanned cards into Smeargle Paint.

## Local LAN and virtual Broadband Adapters

[Mario Kart: Double Dash!!](https://github.com/mstan/MarioKartDoubleDashRecomp#local-lan)
links two GameCubes on one PC for up to eight players. Each window has its
own controllers, monitor and audio settings. Here’s one seven-player race
from both sides of the link.

| GameCube 1 · Four drivers | GameCube 2 · Three drivers |
|:---:|:---:|
| ![Four drivers sharing the first window](docs/preview/lan-four.png) | ![Three drivers and one unused view in the second window](docs/preview/lan-three.png) |

1. Turn on **Mods → Local LAN**. Assign different controllers to **P1** and **P5** first, one for each console.
2. Hover over **GameCubes** to see the port assignments. Add the other players and choose a monitor and audio output for each window.
3. Press **Play**. Wait for LAN Mode to find both consoles, then press **Start** and choose **Start Game**.

![Both GameCubes at the Double Dash LAN Mode menu](docs/screenshots/double-dash-lan.png)

<details>
<summary>How the virtual Broadband Adapters work</summary>

Development builds also offer three to eight consoles for testing.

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

</details>

## Pick a game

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
