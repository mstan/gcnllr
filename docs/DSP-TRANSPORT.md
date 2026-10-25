# DSP HLE mailbox transport

The shared engine presents hardware high/low mailbox registers to the CPU.
BlueWake's donor HLE adapter instead consumes a complete protocol payload.
Publishing a low half must preserve the CPU's raw high half, including bit 31.
The hardware busy flag belongs to status readback; adding it to every HLE
payload changes Zelda's zero sync command into `0x80000000` and halts audio.
Partial high writes do not publish a command. High reads do not consume DSP
mail; DSP low reads do.

The ROM's invalid-command echo is a separate service contract. Actual IROM
echoes the high hardware mailbox register, including its publication busy bit.
`adapt_hle.cmake` reconstructs that bit only in the ROM echo. This does not
alter whole-message Zelda commands. The pinned donor source remains unchanged.

Run the firmware-free wrapper regression independently:

```powershell
cmake -S tests/native_dsp_transport -B G:/your-work/dsp-transport -G Ninja
cmake --build G:/your-work/dsp-transport
ctest --test-dir G:/your-work/dsp-transport --output-on-failure
```

`tests/native_dsp/test_mail.cpp` separately checks actual official-ROM AOT and
actual donor HLE: boot mail, partial publication, echo from raw high halves
0x9234, 0x1234 and zero,
consumption, rejected upload memory and engine recreation. Each invalid-command
case starts from reset; the fixture does not assume repeated invalid commands
are a supported ROM conversation.

Local validation on 2026-10-25 is retained under
`G:/Temp/Codex/gcnllr/diagnostics/dsp161-{transport,rom}`. GCC and Windows Clang
both reproduce the exact old-wrapper raw-zero failure and pass the corrected
wrapper. Both AOT compilers and actual HLE pass the ROM cases. The common-HLE
machine repeats real BIOS controls and title boot/save-load/movement in
`sessions/audio165-bios` and `sessions/audio163-title`, with zero CPU/DSP
interpreter execution, zero misses and unchanged source cards. The title run
includes suspension profiling and does not qualify speed or audible fidelity.
The corresponding actual AOT BIOS route `sessions/aot166-bios` retires 177,841,454
native DSP instructions, zero interpreted instructions and zero misses. Its
first strict title attempt correctly stops at an uncatalogued IRAM image;
the missing image was subsequently captured and compiled for the repeated
title route below.

The first Windows development-interpreter route also exposed a decoded-table
ABI defect: including `DSPIntTables.h` before the complete Interpreter class
produced 24-byte member pointers, whereas Interpreter.cpp used 8-byte pointers.
The table header now includes the complete class before defining its layout.
The historical two-TU fixture fails 24-versus-8; the corrected header passes 8/8
on Windows Clang and 16/16 on GCC. `test_native_dsp_decoder` checks both include
orders and all 65,536 decoded entries. Both toolchains pass this and the actual
ROM-mail regression. This is a portable source fix, with no new host-ISA rule.
Corrected discovery route 172 progresses through 99,055,159 interpreted DSP
instructions and captures four real IRAM images, then rejects a local DMA span.
That later failure is retained; neither discovery route qualifies native title
DSP execution or a completed LLE title substitution.

Rejection trace186 identifies the actual next request: PC0x052d, control0x0004,
DRAM word0x0b00, length227, MEM1 source0x810373d0. Its local range fits; the
only failed check is odd length. Both the pinned donor and current
[Dolphin swapped-copy helpers](https://github.com/dolphin-emu/dolphin/blob/3eb30c7620b4475b2e0404228ba0d2b238a132f1/Source/Core/Core/HW/Memmap.h#L130)
transfer `size / sizeof(u16)` words. The shared host now follows that behavior,
validates the requested MEM1 span and notifies observers only for transferred
bytes. It leaves the trailing byte/next local word unchanged. The existing
allocation-crossing and high-address rejection policies remain bounded safety
limits, without claiming hardware edge-case proof.

`diagnostics/dsp187-odd` retains the actual IFX negative on the prior blanket
odd rejection and corrected GCC/Clang cases for both banks/directions. Engine,
mailbox and decoder regressions also pass. Development route189 then completes
all nine BIOS/title/save-load/movement
checkpoints and captures the four actual IRAM images. It executes interpreted
DSP code deliberately for coverage and is not native acceptance.

A fresh catalog prepared only from those captured bytes drives strict route192:
936,515,515 native DSP instructions, six bindings, zero interpreter instructions,
zero misses and a complete clean-shutdown execution journal. The same host
passes real BIOS controls in route193. Both preserve the source memory card;
actual framebuffers and advancing execution observations are retained under
`sessions/aot192-title` and `sessions/aot193-bios`. This establishes a functioning
DSP LLE replacement alongside the current graphics/SDK HLE providers. These
bounded routes do not establish ten-minute gameplay, full speed or audio
fidelity: route192 still records starvation and queue drops while unpaced.
The normal HLE build remains the performance path.

Catalog reuse checks the complete requested IRAM set and its capture directory,
including additional uploads in a previously recorded discovery. An explicit
new selection cannot silently reuse an older subset. The regression reproduces
that old failure, then checks replacement, added images, narrowing, unchanged
reuse and empty-selection rejection with the real synthetic-code generator.
The complete route189 catalog also reuses without modifying its receipt or code.
