# Donor decisions

Initial public-source audit: 2026-10-23. Upstream gameplay/performance statements
below have not been reproduced unless STATUS.md explicitly records them.

| Project | Useful boundary | Initial decision |
|---|---|---|
| [chrissotraidis/bluewake](https://github.com/chrissotraidis/bluewake) | Complete native Wind Waker source pipeline, DOL/REL handling, host, graphics/audio/input/card services | Pinned comparison and substantial HLE donor; separately qualify its direct-title route and the main real-IPL route |
| [encounter/aurora](https://github.com/encounter/aurora) | MIT GX/WebGPU, disc/input/card host services | Preferred permissive service donor; BlueWake currently uses its own pinned fork |
| [sonsegajp/SA2B](https://github.com/sonsegajp/Sonic-Adventure-2-Battle-Recompiled) | Separate compiler/runtime, 95 modules, Aurora command adapter, native audio/services | Substantial reuse candidate, including PolyForm Noncommercial components explicitly authorized by the owner; preserve component terms and attribution. Current audit is source comparison, not imported code or a measured SA2B build. |
| [rob646464/Luigi's Mansion](https://github.com/rob646464/luigis-mansion-recompiled) | Compiler, Aurora integration, memory layout, EFB effects and shader preparation | Candidate; clarify original-code rights before importing; component licenses alone are not a root license |
| [lunchbox-recomp/gcn-recomp](https://github.com/lunchbox-recomp/gcn-recomp) | MIT shared compiler/runtime with per-title `gcn_add_game()` profiles | Additional substantial-fork candidate with an existing multi-game boundary |
| [lunchbox-recomp/dragoon](https://github.com/lunchbox-recomp/dragoon) | MIT Kirby Air Ride title profile; upstream reports full-speed four-player City Trial on an M4 Max | Generalization reference; bounded routes and incomplete audio disclosed upstream |
| [jstncg/melee-macos-recomp](https://github.com/jstncg/melee-macos-recomp) | ARM64 AOT/strict coverage, input/audio; upstream roughly 60 FPS claim | Secondary reference; ModernGekko/Dolphin lineage |
| [sp00nznet/gcrecomp](https://github.com/sp00nznet/gcrecomp) | MIT parsers, helpers, TEV and hardware definitions | Selective candidate; service stubs/incomplete draw/audio paths exclude full-runtime qualification |
| [sp00nznet/ww](https://github.com/sp00nznet/ww) | Asset/rendering experiments | Reference only: upstream says host drives the frame loop rather than the game |
| [KaiserGranatapfel/GameCubeRecompiled](https://github.com/KaiserGranatapfel/GameCubeRecompiled) | Rust translation/analysis alternatives | Lower priority; no established local performance/compatibility evidence |
| [emu-russia/pureikyubu](https://github.com/emu-russia/pureikyubu) | CC0 hardware/device source and additional reference | Candidate for bounded reference gaps; retain compatibility limits |
| [Dolphin](https://github.com/dolphin-emu/dolphin) | Established low-level devices, DSP and comparison runner | GPL donor/reference; shared ancestry is not independent corroboration |

The owner recalls four related sonsegajp projects (Wind Waker, Billy Hatcher,
SA2B and Kirby). The public user repository list inspected on this date
exposes SA2B, but no identified GameCube Wind Waker/Billy Hatcher/Kirby siblings.
Repository search did not establish their locations. No private URLs or code
were supplied. Do not invent a four-way unification or claim those titles
work. Compare and consolidate actual available implementations when the
relevant public sources become identifiable. The project structure permits
that change without rebuilding the LLE BIOS layer.

BlueWake's upstream performance notes separate the original 30 Hz game from
60/120 Hz interpolated presentation. SA2B and Luigi's Mansion also advertise
interpolation. Treat steady game execution, distinct content and host presents
as separate metrics when selecting donors.

The resumed burndown now includes a pinned [cross-donor source comparison](DONOR-COMPARISON.md).
BlueWake is the measured Wind Waker reference, not the only architectural
reference. A shared renderer or several forks of one runtime do not establish
independent corroboration or general GameCube compatibility.

Local BlueWake evidence now includes two actual rendered Outset Island frames
and an input route which changes the player position after the opening finishes.
Both headless and rendered runs completed 23,000 retraces. The rendered run took
151.828 seconds on a Ryzen 7 9800X3D / RTX 3080 Ti, with interpolation disabled
and wall pacing disabled. Its final game/present reports were about 40–50 Hz;
those unpaced counters are not a paced endurance or full-game qualification.
The audio summary records substantial dropped frames, so audio delivery/fidelity
remains unqualified. This is a useful tested donor, not an assertion that the
separate runtime already satisfies gcnllr's BIOS and replacement contracts.

The Xbox precedent is substantial reuse at a useful ownership boundary,
verified binary/ABI bindings, maintained bounded LLE fixtures and real scene
validation. Some substantial Xbox donor experiments were slower; native code
counts and successful imports did not by themselves establish speedups.
