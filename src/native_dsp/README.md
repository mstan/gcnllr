# Build-selected DSP engines

Both engines are provided by the pinned `gc-dsp-core` package at
`third_party/lle/runtime/dsp_lle/native`; this directory retains only the
consumer build adapter. They implement `include/gcnllr/native_dsp.h` over the machine's MEM1,
ARAM, timebase and synchronous memory/interrupt callbacks. HLE retains the
BlueWake/Dolphin native microcode services. The floor uses the maintained
Dolphin DSP device and a private static code catalog; it stops on missing
code. A separate `interpreter-development` build assists discovery and oracle
comparisons. It cannot qualify an accepted route.

The API accepts **DSP cycles**. Its machine caller must divide elapsed CPU
cycles by six once and carry the remainder. Register reads do not create
time. MEM1 observers run before reading or writing bytes. Failed observations
and native misses latch a terminal error and return failure through the C ABI.
ARAM is a separate address domain. Only one engine instance may be alive in a
process because the borrowed DSP services use process-local host callbacks.

The package's `adapt_hle.cmake` derives a single ROM-service translation unit inside the
build directory and leaves donor sources untouched. Official DSP ROM AOT and
development-interpreter probes reproduce a mailbox echo discrepancy in donor
HLE: the ROM echoes the published high half while HLE echoed the low half.
The derived source corrects that result. The adapter also preserves high/low
mail publication semantics when calling the donor's whole-message API.

The standalone tests in `tests/native_dsp` require user-supplied ROM/coefficient
files and a private catalog from the engine's `tools/dsp_prepare.py`. The
GameCube Menu title owns its capture route in `qa/prepare_dsp.py`. ROMs, microcode and
generated catalog bodies must stay outside this repository. Engine probes
cover ROM execution, mailbox results, DMA observation/order, clock, lifecycle,
and terminal errors. They do not establish BIOS/game audio equivalence.

The machine now selects these engines through the common AI/ARAM/AID service.
Strict AOT title192 and BIOS193 complete bounded real routes with positive
native DSP retirement, zero interpreter execution/misses and preserved source
cards. The HLE provider also completes the current normal host routes269/270.
See STATUS.md and docs/DSP-TRANSPORT.md for source identities and limits.
Final-candidate substitution, sustained normal-speed audio and broader gameplay
remain open; bounded boot is not full DSP or audio-fidelity qualification.
