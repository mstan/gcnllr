# SPDX-License-Identifier: MIT
"""Translate private DSP code images to portable, opcode-specialized native C++."""
from __future__ import annotations
import argparse
import hashlib
import json
from pathlib import Path
import re
from common import ROOT, write_json

DSP = ROOT/"third_party/lle/runtime/dsp_lle"


def opcode_rows(text: str, name: str, count: int):
    section = text.split(name,1)[1].split("}};",1)[0]
    rows = [(int(a,16),int(b,16),c) for a,b,c in
            re.findall(r"\{\s*(0x[0-9a-fA-F]+),\s*(0x[0-9a-fA-F]+),\s*&Interpreter::(\w+)\s*\}",section)]
    if len(rows)!=count:raise ValueError(f"DSP opcode table {name} changed: {len(rows)} != {count}")
    return rows


def decoder():
    operators = (DSP/"Core/DSP/Interpreter/DSPIntTables.cpp").read_text()
    main = opcode_rows(operators,"s_opcodes",125)
    extension = opcode_rows(operators,"s_opcodes_ext",25)
    templates = (DSP/"Core/DSP/DSPTables.cpp").read_text().split("s_opcodes =",1)[1].split("}};",1)[0]
    metadata = []
    for line in templates.splitlines():
        row = re.match(r'\s*\{"[^"]+",\s*(0x[0-9a-fA-F]+),\s*(0x[0-9a-fA-F]+),\s*(\d+),',line)
        flags = re.search(r'\b(true|false),\s*(true|false),\s*(true|false),\s*(true|false),\s*(true|false)\s*\}',line)
        if row and flags:metadata.append((int(row[1],16),int(row[2],16),(flags[1]=="true",int(row[3]))))
    if len(metadata)!=230:raise ValueError(f"DSP template table changed: {len(metadata)} != 230")
    def match(raw,rows,default):
        return next((v for op,mask,v in rows if raw&mask==op),default)
    result = []
    for raw in range(65536):
        extended,size = match(raw,metadata,(False,1))
        ext = match(raw&(0x7f if raw>>12==3 else 0xff),extension,"nop") if extended else None
        result.append((match(raw,main,"nop"),ext,size))
    return result


def identity(words):
    value=0xcbf29ce484222325
    for word in words:
        for byte in (word>>8,word&255):value=((value^byte)*0x100000001b3)&0xffffffffffffffff
    return value


def generate(images: list[tuple[int,Path]], out: Path, *, export="GetCatalog", chunk_size=128):
    out=out.resolve()
    if out.is_relative_to(ROOT):raise ValueError("Private DSP outputs must be outside the source repository")
    out.mkdir(parents=True,exist_ok=True)
    decoded=decoder()
    loaded=[];used=set()
    for base,path in images:
        data=path.read_bytes()
        if base not in (0,0x8000) or len(data)!=8192:raise ValueError(f"Expected a full 8192-byte IROM/IRAM image: {path}")
        words=[int.from_bytes(data[i:i+2],"big") for i in range(0,len(data),2)]
        sha=hashlib.sha256(data).hexdigest()
        if any(b==base and s==sha for b,_,s in loaded):continue
        loaded.append((base,words,sha));used.update(words)
    if not loaded:raise ValueError("At least one DSP code image is required")
    if export not in ("GetCatalog","GetFixtureCatalog"):raise ValueError("Invalid catalog export")
    module="module_"+hashlib.sha256("".join(str(base)+sha for base,_,sha in loaded).encode()).hexdigest()[:16]
    declarations=["// Generated DSP AOT code. Private images must not be published.", '#include "Core/DSP/Aot/Aot.h"',f"namespace DSP::Aot::{module} {{" ]
    declarations += [f"void op_{raw:04x}(DSPCore&);" for raw in sorted(used)]
    declarations += ["}"]
    (out/"bodies.h").write_text("\n".join(declarations)+"\n")
    sources=[]
    ordered=sorted(used)
    for chunk,start in enumerate(range(0,len(ordered),chunk_size)):
        lines=['// Private DSP code, statically translated; no runtime opcode decoding.',
               '#include "bodies.h"','#include "Core/DSP/DSPCore.h"',
               '#include "Core/DSP/Interpreter/DSPInterpreter.h"',f"namespace DSP::Aot::{module} {{"]
        for raw in ordered[start:start+chunk_size]:
            main,ext,_=decoded[raw]
            lines += [f"void op_{raw:04x}(DSPCore& core) {{", " auto& state=core.DSPState();",
                      " state.AdvanceStepCounter(); ++state.pc; auto& ops=core.GetInterpreter();"]
            if ext:lines += [f" ops.{ext}(0x{raw:04x});"]
            lines += [f" ops.{main}(0x{raw:04x});"]
            if ext:lines += [" ops.ApplyWriteBackLog();"]
            lines += [" ops.CompleteInstruction();", "}"]
        lines += ["}"]
        name=f"bodies_{chunk:03d}.cpp";(out/name).write_text("\n".join(lines)+"\n");sources.append(name)
    lines=['// Code identities gate every module. Private images must not be published.', '#include "bodies.h"',f"namespace DSP::Aot {{ using namespace {module};"]
    for index,(base,words,sha) in enumerate(loaded):
        lines += [f"static const u16 words_{index}[]={{"]
        lines += [",".join(f"0x{w:04x}" for w in words[i:i+16])+"," for i in range(0,4096,16)]
        lines += ["};",f"static const Body bodies_{index}[]={{"]
        lines += [",".join(f"op_{w:04x}" for w in words[i:i+16])+"," for i in range(0,4096,16)]
        lines += ["};"]
        lines += [f"static const u8 sizes_{index}[]={{"]
        lines += [",".join(str(decoded[w][2]) for w in words[i:i+64])+"," for i in range(0,4096,64)]
        lines += ["};"]
    lines += ["static const Image images[]={"]
    for index,(base,words,sha) in enumerate(loaded):
        lines += [f'{{0x{base:04x},4096,0x{identity(words):016x}ULL,words_{index},bodies_{index},sizes_{index},"{sha}"}},']
    lines += ["};",f"Catalog {export}() {{return {{images,sizeof(images)/sizeof(*images)}};}}","}"]
    (out/"catalog.cpp").write_text("\n".join(lines)+"\n");sources.append("catalog.cpp")
    # Explicit source list prevents an older/larger catalog's stale chunks being linked.
    (out/"sources.cmake").write_text("set(GCNLLR_DSP_AOT_SOURCES\n"+"".join(f' "${{CMAKE_CURRENT_LIST_DIR}}/{n}"\n' for n in sources)+")\n")
    write_json(out/"identity.json",{"generator":hashlib.sha256(Path(__file__).read_bytes()).hexdigest(),
        "isa_tables":{str(p.relative_to(DSP)):hashlib.sha256(p.read_bytes()).hexdigest() for p in
                      (DSP/"Core/DSP/DSPTables.cpp",DSP/"Core/DSP/Interpreter/DSPIntTables.cpp")},
        "semantics":"fixed native calls with constant instruction operands; no Step/ExecuteInstruction/opcode lookup",
        "images":[{"base":base,"sha256":sha,"fnv64":f"{identity(words):016x}","words":len(words)} for base,words,sha in loaded],
        "native_bodies":len(used),"sources":sources})
    return decoded


def generate_fixture(root: Path):
    root.mkdir(parents=True,exist_ok=True)
    operators=(DSP/"Core/DSP/Interpreter/DSPIntTables.cpp").read_text()
    words=[]
    for op,mask,_ in opcode_rows(operators,"s_opcodes",125):
        for bits in (0,0xffff,0x5555,0xaaaa):words.extend((op|(bits&~mask&0xffff),0x0100))
    for raw in range(256):words.extend((0x3000|raw,0x0100))
    words += [0]*(4096-len(words))
    words[0xf00:0xf06]=[0,4,8,0x029f,0x8f00,0] # NOP/DAR/IAR/JMP repeat, for budget tests.
    ram=[0]*4096
    def save(name,data):
        path=root/name;path.write_bytes(b"".join(w.to_bytes(2,"big") for w in data));return path
    irom=save("fixture-irom.bin",words);iram=save("fixture-iram.bin",ram)
    generate([(0x8000,irom),(0,iram)],root/"catalog",export="GetFixtureCatalog",chunk_size=65536)
    write_json(root/"fixture.json",{"single_instruction_cases":1512//2,"loop_pc":0x8f00})


def emit_decoder_check(out: Path):
    decoded=decoder();names=sorted({name for pair in decoded for name in pair[:2] if name})
    indexes={name:i for i,name in enumerate(names)}
    lines=['// Generated from public ISA tables; exhaustive offline decoder check.',
           '#include "Core/DSP/DSPTables.h"','#include "Core/DSP/Interpreter/DSPIntTables.h"',
           '#include "Core/DSP/Interpreter/DSPInterpreter.h"',"using namespace DSP;", "int main() {",
           " InitInstructionTable(); Interpreter::InitInstructionTables(); Interpreter::FinalizeInstructionTables();",
           " const Interpreter::InterpreterFunction functions[]={"+",".join("&Interpreter::Interpreter::"+name for name in names)+"};"]
    for member in (0,1,2):
        values=[pair[member] if member==2 else indexes[pair[member]] if pair[member] else 255 for pair in decoded]
        lines += [f" static const unsigned char expected_{member}[]={{"]
        lines += [",".join(map(str,values[i:i+128]))+"," for i in range(0,65536,128)]
        lines += ["};"]
    lines += [" for (unsigned raw=0;raw<65536;raw++) {auto& d=Interpreter::GetDecodedOp(raw);",
              " if (d.main!=functions[expected_0[raw]]) return 1;",
              " if (d.extension!=(expected_1[raw]==255 ? Interpreter::InterpreterFunction{} : functions[expected_1[raw]])) return 2;",
              " if (GetOpTemplate(raw)->size!=expected_2[raw]) return 3;}",
              " return 0;}"]
    out.parent.mkdir(parents=True,exist_ok=True);out.write_text("\n".join(lines)+"\n")


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--irom",type=Path)
    parser.add_argument("--iram",type=Path,action="append",default=[])
    parser.add_argument("--out",type=Path)
    parser.add_argument("--decoder-check",type=Path)
    parser.add_argument("--fixture-dir",type=Path)
    args=parser.parse_args()
    if args.fixture_dir:generate_fixture(args.fixture_dir)
    if args.decoder_check:emit_decoder_check(args.decoder_check)
    if not args.decoder_check and not args.fixture_dir:
        if not args.irom or not args.out:parser.error("--irom and --out are required")
        generate([(0x8000,args.irom)]+[(0,p) for p in args.iram],args.out)


if __name__=="__main__":main()
