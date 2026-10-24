# SPDX-License-Identifier: MIT
"""Compile the actual IPL-installed low physical exception-vector slots."""
import argparse
import json
from pathlib import Path
from common import digest, environment, run, work_root, write_json


def fnv(data):
    value = 0xCBF29CE484222325
    for byte in data:
        value = ((value ^ byte) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return value


def prepare(work: Path, compiler: Path, lowmem: Path, jobs=2, title_page: Path | None = None, *, bios_only: bool | None = None):
    if bios_only is None:bios_only=title_page is None
    if bios_only and title_page:raise ValueError("BIOS-only vectors cannot include a title page")
    base = work / ("reference/vectors-bios" if bios_only else "reference/vectors")
    if title_page:
        page = title_page.read_bytes()
        if len(page) != 4096 or bytes.fromhex("4c000064") not in page[0xC00:0xD00]:
            raise ValueError("Expected an executed title exception-vector page")
        base.mkdir(parents=True, exist_ok=True)
        (base / "title-page.bin").write_bytes(page)
    title_input = None if bios_only else base / "title-page.bin"
    identity = {"lowmem": digest(lowmem), "compiler": digest(compiler), "version": 4,
                "title_vectors": digest(title_input) if title_input and title_input.is_file() else None}
    stamp = base / "identity.json"
    if (stamp.is_file() and json.loads(stamp.read_text()) == identity and
            (base / "vectors.c").is_file() and (base / "code/generated/generated.h").is_file()):
        return base
    data = lowmem.read_bytes()
    if len(data) != 0x3000:
        raise ValueError("Expected real guest-installed low-memory dump")
    slots = [(address, data[address:address+0x100]) for address in range(0x100,0x1800,0x100)
             if any(data[address:address+0x100])]
    if not slots:
        raise ValueError("No installed exception code")
    base.mkdir(parents=True, exist_ok=True)
    # Three contiguous groups stay below the compiler's segment limit; the
    # 64-instruction chunks still align with each 256-byte vector slot.
    groups = [(0x100,0xA00),(0xC00,0x1000),(0x1300,0x1800)]
    for start,end in groups:
        (base / f"{start:04x}.bin").write_bytes(data[start:end])
    arguments = [compiler, "--gamecube-ipl", base / "0100.bin", base / "code",
                 "--base", "0x100", "--entry", "0x100",
                 "--symbol-suffix", "_vectors", "--chunk-instructions", "64", "-j", jobs]
    for address,_ in groups[1:]:
        arguments += ["--segment", f"{hex(address)}:{base / f'{address:04x}.bin'}"]
    run(arguments, env=environment(work), log=base / "generate.log")
    ranges = ",\n".join(f"    {{0x{address|0x80000000:08X}u, 0x{(address+0x100)|0x80000000:08X}u}}" for address,_ in slots)
    hashes = ",\n".join(f"    0x{fnv(code):016X}ull" for _,code in slots)
    title_declarations = ""
    title_fallback = "return 0;"
    title_invalidation = ""
    if title_input and title_input.is_file():
        title_data = title_input.read_bytes()
        (base / "title-body.bin").write_bytes(title_data[0x100:])
        run([compiler, "--gamecube-ipl", base / "title-body.bin", base / "title-code",
             "--base", "0x100", "--entry", "0x100", "--symbol-suffix", "_title_vectors",
             "--chunk-instructions", "64", "-j", jobs],
            env=environment(work), log=base / "generate-title.log")
        title_slots = [(a,title_data[a:a+0x100]) for a in range(0x100,0x1000,0x100)
                       if any(title_data[a:a+0x100])]
        title_ranges = ",\n".join(f"{{0x{a|0x80000000:08X}u,0x{(a+0x100)|0x80000000:08X}u}}" for a,_ in title_slots)
        title_hashes = ",\n".join(f"0x{fnv(code):016X}ull" for _,code in title_slots)
        (base / "title-vectors.c").write_text(f'''/* SPDX-License-Identifier: MIT */
#include "title-code/generated/generated.h"
#include "cpu/aot_module.h"
static const GcnAotRange ranges[] = {{{title_ranges}}};
static const u64 hashes[] = {{{title_hashes}}};
static u8 states[{len(title_slots)}];
static GcnAotModule module = {{ranges,hashes,states,{len(title_slots)}}};
int gcnllr_title_vectors_call(CPUState* cpu,u32 address) {{
    return gcn_aot_module_dispatchable(&module,cpu,address,NULL)
        ? dolrecomp_call_original(cpu,address) : 0;
}}
void gcnllr_title_vectors_invalidate(u32 address,u32 size) {{
    gcn_aot_module_invalidate(&module,address,size);
}}
''')
        title_declarations = "int gcnllr_title_vectors_call(CPUState*,u32);\nvoid gcnllr_title_vectors_invalidate(u32,u32);"
        title_fallback = "return gcnllr_title_vectors_call(cpu,address);"
        title_invalidation = "gcnllr_title_vectors_invalidate(address,size);"
    source = f'''/* SPDX-License-Identifier: MIT */
#include "code/generated/generated.h"
#include "cpu/aot_module.h"
#include "cpu/native_code.h"
{title_declarations}
static const GcnAotRange ranges[] = {{\n{ranges}\n}};
static const u64 hashes[] = {{\n{hashes}\n}};
static u8 states[{len(slots)}];
static GcnAotModule module = {{ranges, hashes, states, {len(slots)}}};
static int call(CPUState* cpu, u32 address) {{
    if (gcn_aot_module_dispatchable(&module, cpu, address, NULL))
        return dolrecomp_call_original(cpu, address);
    {title_fallback}
}}
static void invalidate(u32 address, u32 size) {{
    gcn_aot_module_invalidate(&module, address, size);
    {title_invalidation}
}}
void gcnllr_vectors_install(void) {{
    gcn_native_code_set_candidate(0x100u, 0x1800u, call, invalidate);
}}
'''
    (base / "vectors.c").write_text(source)
    write_json(stamp, identity)
    return base


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work-root", required=True)
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--title-page", type=Path)
    args = parser.parse_args()
    work = work_root(args.work_root)
    stamp = json.loads((work / "reference/ipl.json").read_text())
    generated = Path(stamp["generated"])
    compiler = work / "reference/build/reference/compiler/dolrecomp.exe"
    print(prepare(work, compiler, generated.parents[1] / "lowmem.bin", args.jobs, args.title_page))


if __name__ == "__main__":
    main()
