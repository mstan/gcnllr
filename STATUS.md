# Implementation status

The normal disc player uses HLE boot, the disc apploader and title code
generated from original disc inputs. The original IPL remains a separate
build choice. Both use host DSP HLE for supported microcodes and the shared native
GX/Aurora service. Static native code retains low-level instruction semantics;
that label alone does not prove a whole subsystem is HLE.

The engine owns the launcher, original-image preparation, build, run and
packaging entry points. Consumers declare identity, capabilities, artwork and
their own hook bodies. Shared runtime, PowerPC, DSP and launcher mechanisms
come from their pinned repositories. BlueWake is a donor dependency.

Every player links the counted CPU interpreter. Instruction, target and changed
code misses continue without the coverage-QA stop policy. DSP AOT likewise keeps
its counted fallback. Diagnostic histories are development-only. Bounded hitch
events and per-field costs are always enabled and saved in the session at exit.
Ordinary player builds link no localhost control transport. Only development
builds compile TCP controls, which require a nonzero port to start. QA selection
and review packaging alone do not enable them. Owner reviews that need controls
use optimized development builds and are never publishable. Release packaging
rejects development builds and listener-bearing executables. Mods may write guest RAM and the loaded
image; the original file remains read-only.

Use `tools/title.py` for consumers. Local iteration is quick; releases are
optimized. The deliberate `lle` build remains the accuracy floor. HLE/LLE
subsystem selection is fixed at build time. Current-build snapshots are
disposable and have no cross-build compatibility requirement. Native in-game
saves remain protected.

Source/build evidence is distinct from runtime and human acceptance. No complete
title, unknown DSP ucode family, new performance result or broad hardware
qualification is claimed here. Preserve the existing accepted BIOS baseline;
additional BIOS-only qualification is listed in
[DEFERRED-QUALIFICATION.md](docs/DEFERRED-QUALIFICATION.md).

Historical reports remain historical; their zero-fallback comparisons do not
define player gates. Current checks are a build and one hidden, muted launcher
Play run with a picture, then the relevant owner review. No suite, comparison
rig or repeated acceptance is required.
