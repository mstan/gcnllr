# BIOS service composition

The Windows CLI defaults to `machine-native`, the optimized real-reset BIOS
runtime. HLE is the normal selection. `--lle GROUP` replaces a complete provider
group at build time; it does not dismantle the internals of the optimized
implementation. Choices are repeatable and independent. No live switching,
state conversion or backward compatibility is required.

| Group | Optimized HLE implementation | Cooperating LLE implementation |
|---|---|---|
| `graphics` | Retail FIFO frontend, GXCore and Aurora GPU service | Machine CP/XF/BP/TEV/raster/EFB-copy/PE path |
| `firmware` | Verified native IPL wait, matrix operations, text/glyph submission and GX setup batches | Original statically compiled firmware routines |
| `clock` | Bounded device clock batching and MMIO observation barriers | Device progression after individual CPU blocks |

Reset, IPL loading, CPU state, MEM1, PI/interrupts, VI, EXI/SRAM/cards, SI and
disc devices remain machine-owned in these compositions. The shared Aurora
window/input presenter can display LLE-produced XFBs. This is how the graphics
floor runs in the same infrastructure. A provider need not mimic another
provider's internal state graph. Pure host optimizations such as memory write
tracking and instruction-derived time remain available on both sides.

The graphics caller contract is ordered retail command consumption, guest
resource reads, actual EFB/XFB bytes and completion effects. Firmware callers
use the supported guest entry/continuation and memory contract documented in
[BIOS.md](BIOS.md). Clock callers receive conserved elapsed device time and
observations flushed before dependent MMIO. The existing FIFO, GPU, matrix,
wait and clock tests exercise these boundaries; booting alone proves less.

## Build and compare

```powershell
# Normal optimized BIOS, with development miss capture
py -3 tools/gcnllr.py build --work-root G:/Temp/Codex/gcnllr --bios F:/path/to/bios
py -3 tools/gcnllr.py run --work-root G:/Temp/Codex/gcnllr --bios F:/path/to/bios --session owner --playtest

# Retain GPU performance while replacing two groups with their LLE providers
py -3 tools/gcnllr.py build --work-root G:/Temp/Codex/gcnllr --bios F:/path/to/bios --lle firmware --lle clock --strict
py -3 tools/gcnllr.py run --work-root G:/Temp/Codex/gcnllr --bios F:/path/to/bios --session mixed --lle firmware --lle clock --strict --playtest

# Build and execute all eight combinations on identical guest-field inputs
py -3 tools/check_bios_composition.py --work-root G:/Temp/Codex/gcnllr --bios F:/path/to/bios --session matrix --matrix
```

Each composition has a distinct executable name and completed build receipt.
The executable exposes its compiled provider identity; the route checker
compares that against the requested identity and receipt. Strict binaries
reject CPU misses before interpreting. Development builds keep the separately
authorized native-first discovery policy.

The deterministic route uses real SI input at fixed VI fields, parks at native
dispatch boundaries and retains actual XFB PNG/PPM captures plus execution,
DSP, RTC and input observations. It visits the cube, Options, Sound, Calendar
and card-format prompt. It changes no setting and never confirms formatting.
The fresh disposable cards are not owner saves. Diagnostic checkpoints perturb
host timing, so this route does not qualify performance.

BIOS-only builds use their own `vectors-bios` generated exception module.
An older cached title-vector capture cannot cause game code preparation or
linkage in the BIOS build. The separate title cache remains parked.

`compare_bios_routes.py BASELINE CANDIDATE --out REPORT.json` checks matching
guest inputs/fields, reports actual frame differences and compares captured
PCM. A difference is retained for investigation, not silently passed by a broad
tolerance. `check_bios_delivery.py` separately measures paced VI/XFB cadence,
frame intervals and real WASAPI delivery, with speaker output muted by default.
`--playtest` uses a normal window with normal audio. `--card-fixture PATH` copies
a native raw card into the fresh session without writing its source. A formatted
card reaches the full card manager; the fresh blank card reaches its format
prompt. These are different workloads and must be identified separately.
`--all-screens` measures Options, Sound and Calendar as well, shifting the
same real-input route between live intervals. `--root-seconds` sets the length
of each non-card interval; `--seconds` sets the card interval. Checkpoints are
not used in these delivery measurements.

`--defer-captures` keeps screenshot I/O outside the measured route. The final
CSV is buffered during execution and records actual presentation timestamps,
copy-readback time and main-thread CPU cycles; it flushes at shutdown.
`delivery-run.json` covers cold boot and navigation as well as measured screen
intervals. Cumulative underruns and drops must remain zero. `--fail-fast`
ends a run cleanly after a detected audio failure, retaining complete journals.

## Checked scope, 2026-10-23

All eight `bios-contract45-*` builds completed all five screens with zero CPU
interpreter instructions and zero native misses. Within HLE graphics, changing
firmware, clock or both gives byte-identical captures at all five fields and
byte-identical captured PCM. The four LLE graphics combinations also boot, but
show softer filtering and different glass detail. Their images do not establish
visual equivalence with HLE. Graphics qualification remains open.

The follow-up `bios-contract-aot51-*` matrix also completes all eight
compositions with zero CPU/DSP interpreter instructions and zero native misses.
Each executes 565–579 million native DSP instructions. Firmware/clock
substitution again gives exact five-screen captures and 30-second PCM. LLE
graphics still differs. The clock/MMIO barrier wiring is independent of the
graphics choice, with production-bus checks for both clock policies.

The separate DSP AOT execution choice is described in [DSP-AOT.md](DSP-AOT.md).
It preserves low-level DSP behavior; native execution itself is not a claim of
an HLE audio replacement. Current high-performance defaults remain intact.

Paced AOT run `bios-aot-delivery49` passes its 20-second cube interval:
59.96 VI fields/sec, zero underruns/drops, maximum present interval 23.20 ms.
Its card interval fails: 46.82 fields/sec and 947 underruns. No pristine BIOS
speed/visual/audio acceptance is claimed. Games remain parked.

The follow-up bus/FIFO optimization caches the most recently accessed MMIO
device and appends a fitting four-byte gather write together. It preserves
canonical addresses, byte order, partial gathers, 32-byte burst/interrupt
effects and FIFO wraparound. Both LLE and HLE compositions retain these host
optimizations. `bios-bus-cache55-h-h-h` matches the prior five frames and PCM
exactly, with zero CPU/DSP fallback or misses; 53/53 regressions pass.
Paced `bios-bus-delivery56` improves the measured card interval to 52.47 VI Hz,
17.15 ms main-thread CPU per field and 654 underruns in 20 seconds. It still
fails. Its cube interval is 59.92 VI Hz with zero underruns but one 61.55 ms
presentation gap, so that interval also fails the no-gap check. Sustained BIOS
acceptance remains open.
