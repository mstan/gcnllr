# Common native audio hardware

The AI clock, ARAM controller, AID DMA/PCM sink and masked interrupt latches
share one machine-owned implementation. Only the DSP engine is selected at
build time through `native_dsp.h`. The default HLE implementation retains the
donor's optimized microcode services. The AOT floor uses the same MEM1, ARAM,
timebase, device deadlines and PCM output. There is no second CPU or synthetic
boot state in this boundary.

The caller supplies the actual buffers and synchronous memory callbacks.
`prepare` observes pending GPU data; `written` must journal old bytes and notify
native code, reservations and resource epochs before bytes change. PCM reads
use read preparation. ARAM has a distinct address domain. Both engine and
PCM errors latch a terminal failure; handled device failures do not become
unhandled MMIO accesses. Keep these dependencies alive through final DSP flush.

AI uses the maintained per-sample floor and unchanged 486 MHz CPU time, with
the exact 32 kHz half-cycle remainder and its own PI cause `0x20`. DSP, ARAM
and AID share cause `0x40`. The common wrapper divides CPU cycles by six only
once for the DSP engine. Budget counts and retired instructions remain distinct.

ARAM copies preserve the pinned source's register masks, immediate byte effects,
246 CPU cycles per 32-byte completion, mode4 mirroring and initial-address
ARAM/HSP routing. HSP None preserves destination bytes. AID reuses the donor's
32/48 kHz primitive and converts BE right/left to host signed-16 left/right
once. Enable interrupts retain the pinned 200-cycle deadline; separate pending
events survive disable/reset. DSP reset disables AID consumption.

`tests/native_audio` runs the actual selected engine and donor DMA code with
a recording platform sink. The component contracts pass with HLE and strict
AOT, including terminal PCM rejection. `tests/test_native_ai.py` compares
20,000 operations with the maintained independent AI device. These checks do
not qualify sustained delivery or full audio fidelity. Normal-machine
attachment and bounded real BIOS/title routes now pass with both HLE and
strict AOT DSP; see STATUS.md and docs/DSP-TRANSPORT.md for exact evidence.
Final-candidate substitution and sustained gameplay/audio acceptance remain
open.
