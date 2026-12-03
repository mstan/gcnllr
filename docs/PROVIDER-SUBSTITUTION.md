# Native-machine provider substitution

The required contract is a build-time replacement inside the integrated
machine, retaining actual reset/IPL, apploader, DOL and live REL execution.
Results from the earlier reference composition do not establish this gate.
The optimized providers may own several corresponding low-level services and
retain substantially different internals. Other optimizations stay enabled.

| Group | Current fast implementation | Low-level replacement and evidence |
|---|---|---|
| CPU execution | Verified static DOL/live-REL bodies and optimized calls | Same original compiled guest bodies; no interpreter required. Broader transitions still need qualification. |
| SDK math/vector/J3D/skinning | Checked donor native kernels | Original native guest bodies. Mixed boot/load/movement with all five groups disabled passed run059; final candidate repeat remains open. |
| Graphics | GXRuntime frontend/GXCore/Aurora with machine-owned LLE CP/PE and VI | Synchronous scalar `src/software_gx` and SDL presenter. ABI7 runs112--114 navigate real BIOS and complete save loading/Outset movement. Run140 repeats the title route with the maintained TEV-bank/pixel-state fix against the preserved ABI7 host: black Link materials corrected, matching game-state checkpoints and close fast-provider captures. Normal ABI8 route196 also completes actual BIOS/title/save-load/movement, and route204 exercises the BIOS menu controls, with zero interpreter execution/misses and preserved source cards; inspected Outset capture fixes the prior black materials. Broader rendering/audio qualification and final-candidate repeat remain open. |
| XFB ownership | Immutable GPU copies with observation barriers | Eager ordered materialization. Actual mixed native routes105--108 pass with the same CPU/GPU closure; resident mean28.551 versus eager27.168 updates/sec, both below acceptance. |
| Texture-copy ownership | ABI8 immutable tiled rows and exact RGB565/RGBA8 GPU views | Eager ordered materialization and ordinary RAM decode. Actual GPU plus portable-owner tests cover bytes, quantization, incompatible views, replacement, blocked-publisher eviction and failure. Integrated build/route/performance pending. I8 conversion remains unqualified and uses observation/decode. |
| Audio/DSP/ARAM/AI | Donor native DSP HLE and cooperating DMA/PCM services | Common AI/ARAM/AID hardware with static DSP AOT. GCC/Clang actual contracts, strict title192 and BIOS193 pass on the integrated machine:936,515,515/177,841,780 native DSP instructions, zero fallback/misses. Sustained audio/endurance and final-candidate repeat remain open. |
| EXI/RTC/card, CP/PE, VI/SI | Maintained low-level devices already used by the native machine | These are not absent floors hidden behind an HLE-only implementation. Their device-only adapters borrow the actual CPU's RAM; no legacy CPU executor or state copying is required. |

CPU memory observation is now an explicit immutable preparation choice.
`native_rels.py --memory-mode eager` removes pending-ownership machinery from
the CPU module; every copy must already be published as real MEM1 bytes by the
eager graphics provider. Its compiled mode is2 and its resident binding isNULL.
The guarded mode1 retains module-owned page flags and supports resident copies.
Build-only infers the prepared choice and rejects a different choice; changing
the group requires fresh preparation. Old receipts cannot be relabelled as an
eager generation through a refresh. Both modes retain alias/MMIO, journals,
reservation invalidation and instruction/cycle observation semantics.
GCC and Windows Clang access/binding/codegen contracts pass. The isolated eager
module185 passes actual boot/title/movement and a resident-host rejection;
matched runs200--203 show a27.85% bounded throughput gain over guarded116 on
the same eager178 host. Full normal-workflow generation, final provider mixes
and performance/audio acceptance remain open.

## Graphics wiring

Keep `src/recompcore/graphics.c` and its CP/PE devices. The machine consumes
the RAM FIFO once and passes bytes to the selected renderer. The software
provider must not call the legacy `gcn_gx_tick`, which would consume it again.
Both providers publish active copy bytes through `write_copy` before ordered
BP45/47/48 callbacks. VI owns XFB selection and SI input application.

The software provider advertises no resident-copy capability, uses eager
copies and is synchronous. It exports the same ABI8 entry and a distinct
implementation identity. Bind a display ABI2 before visible start. Hidden
standalone tests without a presenter are not visible-boot evidence.
The old standalone Aurora display source does not compile unchanged against
the current RecompCore Aurora: its draw-blocking and readback-stream APIs are
absent. Do not mix the old display DLL's different Dawn closure into this
machine. The new SDL scanout-only presenter now passes isolated actual render
readback tests on Direct3D11 and SDL software, including resize, bounds,
thread/lifetime checks and preservation of independent audio. Its CMake target
is `gcnllr-software-display-sdl`, enabled by
`GCNLLR_SOFTWARE_GX_SDL_DISPLAY=ON` with the current `SDL3::SDL3` target.
Bind its display ABI2 to the software provider before start. Frozen ABI7
machine runs112--114 establish real BIOS navigation and title loading/movement;
the corrected ABI8 renderer also completes the repeated native title route196.
Its actual framebuffer and game observations are retained; this bounded check
does not qualify exhaustive rendering, audio or performance.

After wiring: repeat the gather/CP/PE contract; exercise real reset/IPL/menu,
apploader and gameplay; compare observable copies/peeks/completions and actual
captures. Unsupported software states must fail explicitly. Do not weaken
the fast renderer's optimizations to match software internals.

A same-FIFO differential fixture now exposes a concrete fast-provider copy
gap. `src/software_gx/test_copy_filter.py` programs BP53/54 and compares actual
copy bytes with independent integer expectations. The earlier GPU source
ignored the programmed vertical weights. The isolated negative record is
`diagnostics/gx-copy-filter101/receipt.json` under the work root. The applied fix
snapshots the filter and required halo rows before clear, passes the normal
GPU tests and participates in actual native routes105--108. These checks do
not isolate a title speed benefit. Horizontal chroma reconstruction also
differs (scalar 1:2:1 taps versus native pair average); that separate behavior
is not qualified by the vertical test.

## Static DSP port checklist

The `src/native_dsp` C ABI and `src/native_audio` common hardware implementation
now have actual component evidence in work-root diagnostics/dsp129,
dsp130-source, dsp131-contract, dsp132-dma, audio133-ai and audio134-common.
The same common hardware test
runs actual HLE and AOT engines, using the donor AID primitive and a recording
PCM sink. Both return matching ROM-mail results and pass timed ARAM/AI/AID
boundaries, 32/48 kHz stereo, reset, and terminal-failure checks. The maintained
AI model supplies 20,000 independent register/clock comparisons. Native DSP
instruction counters are real, while HLE does not relabel host calls as DSP
retirement. The AOT floor also builds with the normal Windows Clang ABI.
Actual common-HLE machine attachment passes BIOS165/title163. Strict native
DSP title192 and BIOS193 also pass with graphics/SDK HLE still enabled; see
DSP-TRANSPORT.md for exact journals, captures and the odd-DMA fix. Sustained
audio quality, performance and final-candidate repeat remain unqualified.

Reuse `third_party/lle/runtime/dsp_lle` and its strict AOT catalog, together
with device-only adaptations of `dsp.c`, `dsp_regs.c` and `ai.c`. Select one
audio implementation/engine in the native build; overlapping Dolphin DSP C++
symbols must not accidentally resolve to the other implementation.
Keep the current host PCM output rather than transplanting a second audio
device. Execute the low-level DSP synchronously on the machine owner.

- Supply and validate the 8192-byte IROM and 4096-byte coefficient ROM,
  catalog identities, initialization failures and singleton lifetime.
- The new engine API accepts DSP cycles. Its common audio hardware divides
  PPC cycles by six once and carries the remainder. The historical reference
  `dsp_lle_update` instead divides internally; do not transplant that second
  conversion. Preserve halted/idle semantics and record budget separately from
  native instruction retirement.
- Keep mailbox-half/control observation ordering, CSR masks and W1C behavior,
  delayed ARAM completion and interrupt reassertion. AI needs its own PI cause
  `0x20`; DSP/AID/ARAM use the DSP cause `0x40`. Include all relevant deadlines.
- Guard actual MEM1 spans in DSP host DMA in both directions, ARAM DMA and
  audio-DMA sample reads. Writes must notify the current machine's native-image,
  dirty/journal and reservation contracts before completion. DSP ARAM access
  is a different address domain. Do not materialize GPU memory on a DSP worker.
- Preserve both 32/48 kHz selection and multiple DMA-boundary crossings, with
  exactly one BE right/left to host signed-16 left/right conversion. The old
  floor's fixed audio-DMA period does not establish this whole contract.
- The new engine uses machine time instead of poll-driven fake time. Actual
  IFX tests reproduce and fix the missing IDMA-out byte effects; invalid local
  spans now throw through the engine's terminal error boundary instead of
  exiting the process. Keep these fixes in the machine integration.
- Report real `dsp_lle_execution_stats`: positive native retirement, interpreter
  count, misses, bindings and failure. The current HLE debug literal zero is
  not an implementation of those counters for a future AOT provider.
- Preserve the vendored masked-external-interrupt fix that resolved the title's
  mailbox stall. Complete final DSP work while RAM, graphics observation,
  write callbacks and the PCM sink still exist.

`tools/dsp_prepare.py` and `dsp_aot.py` already verify private firmware/captured
IRAM, ISA/generator inputs and generated output. Full-image hash plus exact
words qualify bindings; uploads rebind. The BIOS catalog alone does not
establish Wind Waker microcode coverage.

Validate adapter semantics first, then actual BIOS with interpreted LLE and
strict AOT on the same adapter, followed by actual title uploads/offline AOT
generation and a strict BIOS-to-gameplay repeat. Require complete execution
evidence and sustained PCM. This checklist is an audit, not a completed port.

The combined software-GX/native-DSP build also passes real BIOS menu controls
in route206, with 177,842,183 native DSP instructions, zero CPU/DSP interpreter
execution or native misses, a complete journal and preserved source card.
Its final original framebuffer is byte-identical to software/HLE-DSP route204
and contains the complete menu text. An initial contradictory image inspection
was corrected by original-byte/pixel comparison and a closer reread; it was
not a renderer defect. SDK/native CPU optimizations remain enabled. Combined
gameplay/audio and final qualification remain open.
