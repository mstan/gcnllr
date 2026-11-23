# gcnllr

The PowerPC compiler and low-level device/DSP implementations come from pinned
`powerpc-recomp-core`, `gc-wii-core` and `gc-dsp-core` packages at the
established `third_party/lle` paths. Initialize submodules recursively after
checkout. Console composition, boot policy and native service integration remain
owned here. Native GX and DSP engine implementations also come from those
packages; consumer adapters retain no separate implementation copies. The
software GX reference and build-selected DSP floors remain available.

GameCube low-level recompiler: a maintained real-IPL machine reference and
build-selected native/HLE implementations for practical play.

BIOS passes the owner's visual/audio/control validation. **Wind Waker is next.**
Remaining BIOS qualification and speculative tuning are in the
[deferral list](docs/DEFERRED-QUALIFICATION.md), not prerequisites for game work.
Preserve the accepted Aurora baseline and use focused technical checks followed
by owner playtests for the next integration.

Boundary-aware candidate inventory:
[subsystem burndown](docs/SUBSYSTEM-OPTIMIZATION-BURNDOWN.md). Implementation
and testing now prioritize Wind Waker on the accepted Aurora infrastructure.
Prepared A/B recipes:
[optimization matrix](docs/OPTIMIZATION-MATRIX.md). The latest
[BIOS measurements](docs/BIOS-LOAD-RESULTS.md) distinguish partial or
load-confounded changes from qualified performance. Full-speed BIOS and clean
paced audio qualification are deferred. The superseded
[BIOS native-pipeline goal](docs/GOAL-BIOS-NATIVE-PIPELINE.md) is retained for
history; the latest owner checkpoint above controls work order.
Follow-up tracking: [issue#1](https://github.com/mstan/gcnllr/issues/1).

The BIOS executes real reset/IPL with static native code and responsive menus.
The owner accepted its current rendering, controls and audio. Broader endurance
qualification is deferred while Wind Waker proceeds in its separate
`windwakerrecomp` title repository.

The architecture is a fresh LLE/HLE bridge. Both implementations must function
behind interchangeable caller contracts; LLE may be slow and HLE may own
several subsystems or an entire service stack. Selection is at build time.
Compiler, runtime and donor APIs are replaceable, with no backward compatibility
or inherited architecture requirement. Substantial donor forks are permitted.
The current products and experiments are described in STATUS.md; their present
shape does not constrain the final architecture.

The normal Windows CLI now defaults to the optimized BIOS infrastructure.
Machine-native builds also default to static DSP AOT; `--dsp lle` selects the
functioning DSP interpreter floor.
Independent `--lle graphics`, `--lle firmware` and `--lle clock` build choices
replace whole service groups while preserving the optimized implementations.
All eight compositions boot the checked BIOS route. See
[BIOS service composition](docs/BIOS-SERVICES.md) for evidence and open visual
differences, and [DSP AOT](docs/DSP-AOT.md) for static native audio execution.
BIOS speed qualification remains incomplete. See the deferred
[timing/audio follow-up](docs/BIOS-TIMING-FOLLOWUP.md).

This is an engineering project. Build success, firmware boot, a game scene and
full-game compatibility are separate claims. Read [STATUS.md](STATUS.md) for
what has actually been checked.

## Build

Clone with submodules, or run `git submodule update --init --depth 1` after a
source checkout. On Windows, the reference requires MSYS2 MinGW64 GCC, CMake,
Ninja and Python 3.10+. The native donor requires Visual Studio's C++ workload
and clang 17+, CMake 3.25+ and Ninja. Compiler executables remain in their
installed locations; generated data goes to the explicit work root.

```powershell
# ROM-free reference compiler, device and contract checks
py -3 tools/gcnllr.py build reference --work-root G:/Temp/Codex/gcnllr
py -3 tools/gcnllr.py test --work-root G:/Temp/Codex/gcnllr

# Real-reset IPL: supply your own ipl.bin, dsp_rom.bin and dsp_coef.bin
py -3 tools/gcnllr.py build reference --work-root G:/Temp/Codex/gcnllr --bios F:/path/to/firmware

# Explicit native Aurora display/input for that same BIOS/runtime path
py -3 tools/gcnllr.py build bios-aurora --work-root G:/Temp/Codex/gcnllr --bios F:/path/to/firmware

# Same real boot route with content-verified native Wind Waker DOL
py -3 tools/gcnllr.py build bios-aurora --work-root G:/Temp/Codex/gcnllr --bios F:/path/to/firmware --disc F:/path/to/GZLE01.iso --title windwaker

# Developing integrated native GX service on the same reset/IPL/CPU path
py -3 tools/gcnllr.py build machine-native --work-root G:/Temp/Codex/gcnllr --bios F:/path/to/firmware --disc F:/path/to/GZLE01.iso --title windwaker

# Native Wind Waker, translated locally from your disc
py -3 tools/gcnllr.py build windwaker-comparison --work-root G:/Temp/Codex/gcnllr --disc F:/path/to/GZLE01.iso
```

The native build defaults to a portable x86-64 ISA, two compiler jobs, no PGO
training, no gameplay mods and no interpolation. It fetches pinned dependencies
and uses the donor's actual source builder. Its generated module and packaged
disc copy are private local outputs and must not be published.

`bios-aurora` initially replaces display/input at the real VI field boundary.
It retains LLE GX rendering and is not a whole-GX HLE or speedup claim. Its
upstream Aurora library uses an isolated C ABI with the MinGW native CPU build.
`machine-native` uses the adapted Aurora command processor, native geometry
batches and Aurora renderer directly. The fast build excludes the legacy
packet frontend and GXCore state/vertex preparation owner. It retains machine-owned
reset, CPU, RAM, interrupts, VI, disc, persistence and DSP/audio. This build is
under development; integrated boot and gameplay are not yet qualified.
Machine builds default to native-first development execution: try every native
candidate, then log and interpret missing code so the run can continue. Each
session retains unique misses, content identities and actual code pages.
`--coverage` explicitly selects this default. Build and run with `--strict` for
the separate native-only executable, which records the first miss and stops
before interpreting it. Both artifacts remain available; there is no live CPU
policy switch. Interpreter-assisted runs do not qualify static CPU acceptance.
Automated runs capture up to 30 emulated seconds of silent PCM in a fresh
session's `audio.wav`.

```powershell
# Fast BIOS development loop; no disc or title required
py -3 tools/gcnllr.py build machine-native --work-root G:/Temp/Codex/gcnllr --bios F:/path/to/firmware
py -3 tools/gcnllr.py run machine-native --work-root G:/Temp/Codex/gcnllr --bios F:/path/to/firmware --session bios-dev --gpu --paced --duration 120
py -3 tools/gcnllr.py misses --work-root G:/Temp/Codex/gcnllr --session bios-dev

# After fixing/generating missing code, prove the route without fallback
py -3 tools/gcnllr.py build machine-native --work-root G:/Temp/Codex/gcnllr --bios F:/path/to/firmware --strict
py -3 tools/gcnllr.py run machine-native --work-root G:/Temp/Codex/gcnllr --bios F:/path/to/firmware --session bios-strict --gpu --paced --duration 120 --strict
```

`native-misses-summary.json` lists the PC, LR, instruction, content identity and
page file to investigate. `result.json` records retired interpreter instructions
and unique misses; an absent or incomplete journal cannot establish zero fallback.

To turn actual discovery misses into bounded native candidates, use
`tools/prepare_apploader.py --work-root ... --captures .../sessions/NAME/pages`.
For the title's guest-installed physical exception handlers, use
`tools/prepare_vectors.py --work-root ... --title-page .../pages/00000000_HASH.bin`.
Then rebuild with `--strict` and rerun the route with `--strict`. These tools never install
captured machine state. Missing native code still fails the strict build's run;
captured-page discovery is not a substitute for complete title REL support.

## Run and inspect

Native game launches skip the GameCube BIOS picture and audio by default.
The normal firmware setup and retail disc loader still run. Set
`GCNLLR_SHOW_BIOS=1` before launching a game, or pass `--show-bios` to
`gcnllr-native-reset`, to see the full logo sequence. The standalone BIOS
diagnostic still displays the BIOS by default.

```powershell
# Automated reference run: muted, no foreground window, localhost diagnostics
py -3 tools/gcnllr.py run reference --work-root G:/Temp/Codex/gcnllr --bios F:/path/to/firmware --session menu --duration 120
py -3 tools/gcnllr.py probe ping
py -3 tools/gcnllr.py probe screenshot --params '{"path":"G:/Temp/Codex/gcnllr/menu.ppm"}'

# Native game: automated headless route with real input events
py -3 tools/gcnllr.py run windwaker-comparison --work-root G:/Temp/Codex/gcnllr --disc F:/path/to/GZLE01.iso --bios F:/path/to/firmware --session opening --opening

# Owner handoff: normal window and audio
py -3 tools/gcnllr.py run reference --work-root G:/Temp/Codex/gcnllr --bios F:/path/to/firmware --session playtest --playtest --gpu --strict
```

`--gpu` uses the real renderer. A headless semantic run cannot establish
rendering, presentation cadence or audible quality. Each session records its
profile, boot route and logs under the work root. `--playtest` enables audio;
ordinary automated launches are muted. Native and reference are separate
build products; there is no runtime HLE/LLE selector or live state handoff.

The reference's debug protocol supports screenshots, raw controller injection,
CPU/RAM/device queries, coverage journals and audio/presentation observations.
The native donor has its own playback, capture and diagnostic surfaces. The
interfaces are described in [docs/CONTRACTS.md](docs/CONTRACTS.md).

## Architecture and licensing

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md),
[docs/DONORS.md](docs/DONORS.md), [docs/HLE.md](docs/HLE.md) and
[THIRD_PARTY.md](THIRD_PARTY.md).

New original code is MIT. Imported reference and native implementations retain
their own licenses, including GPL. The MIT root license does not relicense
third-party code or GPL-containing binaries. No firmware, game code/data,
user saves or generated guest code belongs in this repository.
