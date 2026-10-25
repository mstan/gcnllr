# Build-selected DSP engines

Both engines implement `include/gcnllr/native_dsp.h` over the machine's MEM1,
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

`adapt_hle.cmake` derives a single ROM-service translation unit inside the
build directory and leaves donor sources untouched. Official DSP ROM AOT and
development-interpreter probes reproduce a mailbox echo discrepancy in donor
HLE: the ROM echoes the published high half while HLE echoed the low half.
The derived source corrects that result. The adapter also preserves high/low
mail publication semantics when calling the donor's whole-message API.

The standalone tests in `tests/native_dsp` require user-supplied ROM/coefficient
files and a private catalog from `tools/prepare_dsp.py`. ROMs, microcode and
generated catalog bodies must stay outside this repository. Engine probes
cover ROM execution, mailbox results, DMA observation/order, clock, lifecycle,
and terminal errors. They do not establish BIOS/game audio equivalence.

**Integration remains open:** attach the engine choice to the machine's shared
AI/ARAM/AID service, propagate failures/counters and identities, then exercise
real BIOS and gameplay provider substitution. These engines are not yet the
machine's selected audio provider. Do not report the existing HLE machine
route as a validated AOT DSP floor.
