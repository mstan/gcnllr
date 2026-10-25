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
title DSP substitution remains under development.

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
