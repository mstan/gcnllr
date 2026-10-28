# Software GX provider

This target implements `GcnllrNativeGxApi` ABI8 using the maintained software
vertex loader, transform, clipper, TEV and rasterizer. It accepts FIFO bytes
already consumed by the machine's CP device. It does not own CP/PE MMIO,
execute a guest CPU, copy an execution state, or select providers at runtime.
The private raster context contains only borrowed MEM1, its size, and a zero
diagnostic PC. No title addresses or startup RAM are installed.

`prepare.py` verifies exact hashes of the existing GPL sources before emitting
private adaptations. It extracts their vertex sizing and retains their scalar
raster arithmetic. The adaptation removes the Windows GX worker and SIMD paths;
the selected implementation is always synchronous scalar C. GCC/Clang C
extensions are currently required. Windows x64 fixtures establish the current
build evidence; other targets and integrated boot remain unqualified.

Copies are eager. Active display rows or tiled texture rows pass through the
machine's `write_copy` callback before the corresponding ordered BP finish/token
callback. Destination stride padding is preserved. The provider advertises zero
optional capabilities and rejects resident ownership callbacks. Gamma copies
and unimplemented raster states fail explicitly; a logged donor trap cannot
silently qualify unsupported work. Z16 target `0xB` has a 32-byte big-endian
4x4 tile implementation. Color peeks convert the actual format-dependent EFB
storage rather than interpreting its raw plane as RGBA.

All API operations are machine-owner-thread operations. Reentrant execution,
drain, presentation, peek or stop is rejected without waiting. A complete FIFO
command executes synchronously; incomplete top-level command bytes remain in
bounded carry. Nested display lists must parse completely and have bounded
recursion. There is no worker or pending-copy lifetime to transfer.

The exported `gcnllr_native_gx_get_api(8)` is the normal machine entry point.
`gcnllr_software_gx_identity_v1()` reports `software-gx-abi10-serial-eager-v1`.
Before visible start, bind a borrowed display ABI2 with
`gcnllr_software_gx_bind_display_v1()`. That API must outlive provider stop.
Hidden contract tests may omit the presenter; visible start without one fails.
`present` snapshots selected YUY2 bytes and optionally publishes them through
the display API. Its input/status are still applied by the machine, not by the
software parser.

Standalone build (use an isolated build directory and one compiler worker):

```text
cmake -S src/software_gx -B <scratch>/build -G Ninja -DCMAKE_C_COMPILER=<gcc-or-clang> -DCMAKE_BUILD_TYPE=Release
cmake --build <scratch>/build --parallel 1
ctest --test-dir <scratch>/build --output-on-failure
```

Parent integration still needs a fixed CMake provider choice, eager-copy
selection, presenter binding, effective identity/source hashes in build
receipts, and a real resetâ†’IPLâ†’apploader boot check. The standalone fixture
does not establish title coverage, integrated timing, visual handoff or speed.

An optional SDL3-only host presenter is available as
`gcnllr-software-display-sdl`. Set `GCNLLR_SOFTWARE_GX_SDL_DISPLAY=ON` after
the current graph has supplied `SDL3::SDL3`; the default is off. It links SDL
and the C++ runtime only. Bind its `gcnllr_display_get_api(2)` through
`gcnllr_software_gx_bind_display_v1` before start. Its provider identity is
`sdl3-display2-owner-yuy2-v1`, exposed by `gcnllr_sdl_display_identity_v1`.
All display operations run synchronously on the starting caller thread. The
normal window is resizable, preserves the supplied title and letterboxes the
actual selected YUY2 field. Integer BT.601 conversion, nearest texture sampling
and SDL rendering contain no guest rasterization. Stop balances only its SDL
video/gamepad references, leaving independently initialized audio intact.

Keyboard mapping matches the native host: arrows move, I/J/K/L control the
C stick, X/Z/C/V map A/B/X/Y, Enter starts, A is Z, S/D are L/R, and keypad
4/6/2/8 are the D pad. Standard SDL gamepad face buttons map A/B/X/Y;
Start, D pad, both sticks, analog triggers and shoulder buttons are supported.
Input is neutral without window focus. Hidden windows ignore physical input
and perform actual `SDL_RenderReadPixels` backbuffer observation before
present, populating DisplayApi2's sample fields. Visible mode omits that
diagnostic work and reports `readback_ready=0`. No audio service is installed.
`test_sdl_display.py --library <DLL>` checks hidden pixels, strided source and
window resizing, bounds, repeated lifecycle, owner-thread rejection, focus
preservation and independent dummy audio survival. Visible controls, integrated
boot/title behavior and performance require separate qualification.
