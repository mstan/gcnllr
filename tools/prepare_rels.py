# SPDX-License-Identifier: MIT
"""Compile disc-derived REL sections independently of their runtime placement."""
import argparse
import json
from pathlib import Path
import re
import struct
from common import digest, environment, run, work_root, write_json
from rel_format import archive_files, decompress, executable_sections

VIRTUAL_BASE = 0x10000000


def collect(files: Path):
    result = {}
    for path in sorted((files / "rels").glob("*.rel")):
        result[path.name] = decompress(path.read_bytes())
    archive = files / "RELS.arc"
    if archive.is_file():
        for name, data in archive_files(archive.read_bytes()):
            if name.endswith(".rel"):
                data = decompress(data)
                if name in result and result[name] != data:
                    raise ValueError(f"Conflicting REL inputs: {name}")
                result[name] = data
    return result


def array(name, values):
    lines = [f"static const u32 {name}[] = {{"]
    for i in range(0, len(values), 12):
        lines.append("    " + ",".join(f"0x{v:08X}u" for v in values[i:i + 12]) + ",")
    return "\n".join(lines) + "\n};\n"


def prepare(work, compiler, files, jobs=2):
    modules = collect(files)
    if len(modules) != 415:
        raise ValueError(f"GZLE01 requires 415 REL modules, found {len(modules)}")
    return prepare_modules(work, compiler, modules, jobs)


def prepare_modules(work, compiler, modules, jobs=2):
    if not modules:
        raise ValueError("No retail REL modules to compile")
    base = work / "reference/rels"
    base.mkdir(parents=True, exist_ok=True)
    env = environment(work)
    identity = {"compiler": digest(compiler), "version": 1,
                "modules": {n: __import__('hashlib').sha256(b).hexdigest() for n, b in modules.items()}}
    stamp = base / "identity.json"
    if stamp.is_file() and json.loads(stamp.read_text()) == identity and (base / "sources.cmake").is_file():
        return base
    descriptors, sources, used_ids = [], [], set()
    for name, data in sorted(modules.items()):
        module_id, sections = executable_sections(data)
        if module_id in used_ids:
            raise ValueError(f"Duplicate REL module ID: {module_id}")
        used_ids.add(module_id)
        for section in sections:
            key = f"rel_{module_id:04d}_s{section.index}"
            output = base / key
            output.mkdir(exist_ok=True)
            image = output / "code.bin"
            image.write_bytes(section.code)
            relocations = output / "relocations.txt"
            relocations.write_text("".join(f"{VIRTUAL_BASE + o:08X} {k}\n" for o, k in sorted(section.relocations.items())))
            run([compiler, "--gamecube-ipl", image, output / "native", "--base", hex(VIRTUAL_BASE),
                 "--entry", hex(VIRTUAL_BASE), "--symbol-suffix", "_" + key,
                 "--relocatable", relocations, "--chunk-instructions", "1024", "-j", jobs],
                env=env, log=output / "generate.log")
            generated = output / "native/generated"
            chunks = sorted((generated / "chunks").glob("*.c"))
            prototypes = (generated / "generated.h").read_text()
            functions = re.findall(r"void (func_([0-9A-F]{8})_" + key + r")\(CPUState\* ctx\);", prototypes)
            if not functions or len(functions) != len(chunks):
                raise RuntimeError(f"Missing native section chunks: {key}")
            words = list(struct.unpack(f">{len(section.code) // 4}I", section.code))
            masks = [0xFFFFFFFF] * len(words)
            for offset, kind in section.relocations.items():
                masks[offset // 4] = 0xFC000003 if kind == 10 else 0xFFFF0000
            catalog = ["#include \"cpu/rel_module.h\"\n"]
            catalog += [array(key + "_words", words), array(key + "_masks", masks)]
            for fn, _ in functions:
                catalog.append(f"extern void {fn}(CPUState*);\n")
            catalog.append(f"static const GcnRelChunk {key}_chunks[] = {{\n")
            for fn, address in functions:
                start = int(address, 16) - VIRTUAL_BASE
                end = min(len(section.code), start + 4096)
                catalog.append(f"    {{{start}u,{end}u,{fn}}},\n")
            catalog.append("};\n")
            catalog.append(f"const GcnRelSection {key} = {{{module_id}u,{section.index}u,{len(section.code)}u,"
                           f"0x{VIRTUAL_BASE:08X}u,\"{name}\",{key}_words,{key}_masks,{key}_chunks,{len(functions)}u}};\n")
            descriptor = output / "section.c"
            descriptor.write_text("".join(catalog))
            sources += [descriptor, *chunks]
            descriptors.append(key)
    catalog = base / "catalog.c"
    catalog.write_text("#include \"cpu/rel_module.h\"\n" +
                       "".join(f"extern const GcnRelSection {n};\n" for n in descriptors) +
                       f"static GcnRelSection sections[{len(descriptors)}];\nvoid gcn_rel_catalog_install(void) {{\n" +
                       "".join(f"    sections[{i}] = {n};\n" for i, n in enumerate(descriptors)) +
                       f"    gcn_rel_set_catalog(sections,{len(descriptors)}u);\n}}\n")
    sources.append(catalog)
    (base / "sources.cmake").write_text("set(GCNLLR_REL_SOURCES\n" +
        "".join(f'  "{p.as_posix()}"\n' for p in sources) + ")\n")
    write_json(stamp, identity)
    write_json(base / "summary.json", {"modules": len(modules), "sections": len(descriptors), "sources": len(sources),
               "boot_route": "guest-owned-load-and-relocation", "qualification": "unverified"})
    return base


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work-root", required=True)
    parser.add_argument("--jobs", type=int, default=2)
    args = parser.parse_args()
    work = work_root(args.work_root)
    print(prepare(work, work / "reference/build/reference/compiler/dolrecomp.exe",
                  work / "reference/windwaker/extracted/files", args.jobs))
