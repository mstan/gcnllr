# SPDX-License-Identifier: MIT
"""Discover real BIOS DSP uploads, then compile a private static code catalog."""
from __future__ import annotations
import argparse
import json
from pathlib import Path
import time
from common import ROOT,digest,work_root,write_json
from dsp_aot import DSP,generate


def prepare(work: Path,bios: Path,*,jobs=2,port=45474,captures: Path|None=None,library: Path|None=None) -> Path:
    directory=work/"reference/dsp-aot";catalog=directory/"catalog"
    stamp=directory/"preparation.json"
    identity={"firmware":{name:digest(bios/name) for name in ("ipl.bin","dsp_rom.bin","dsp_coef.bin")},
              "compiler":digest(ROOT/"tools/dsp_aot.py"),
              "tables":{str(p.relative_to(DSP)):digest(p) for p in
                        (DSP/"Core/DSP/DSPTables.cpp",DSP/"Core/DSP/Interpreter/DSPIntTables.cpp")}}
    if stamp.is_file():
        previous=json.loads(stamp.read_text())
        old_captures=Path(previous["captures"])
        valid_captures=all((old_captures/name).is_file() and digest(old_captures/name)==sha
                           for name,sha in previous["code_images"].items())
        requested=captures if captures is not None else old_captures
        requested_images={p.name:digest(p) for p in sorted(requested.glob("iram-*.bin"))}
        # Capture selection is an input, including newly uploaded images. A
        # valid subset of old files cannot establish the requested coverage.
        same_captures=(requested.resolve()==old_captures.resolve() and
                       requested_images==previous["code_images"])
        if previous["identity"]==identity and valid_captures and same_captures and all((catalog/name).is_file() and digest(catalog/name)==sha
                for name,sha in previous["outputs"].items()):
            print("Reusing verified private DSP AOT catalog",flush=True);return catalog
        if previous["identity"]["firmware"]==identity["firmware"] and captures is None:
            if valid_captures:captures=old_captures
    if captures is None:
        from reference_build import ReferenceBuild
        from check_bios_composition import run_route
        generated=Path(json.loads((work/"reference/ipl.json").read_text())["generated"])
        library=library or work/"native/app/gcnllr-services/gcnllr-native-gx.dll"
        floor=ReferenceBuild(work,jobs,coverage=False,native_gx=library,dsp="lle")
        floor.configure(generated);floor.compile("gcn_boot")
        name="dsp-discovery-"+time.strftime("%Y%m%d-%H%M%S")
        session=run_route(work,bios,[],name,port,240,"lle")
        captures=session/"dsp-code"
    images=sorted(captures.glob("iram-*.bin"))
    if not images:raise ValueError(f"No real DSP uploads captured in {captures}")
    generate([(0x8000,bios/"dsp_rom.bin")]+[(0,p) for p in images],catalog)
    generated_files=[catalog/"bodies.h",catalog/"catalog.cpp",catalog/"identity.json",catalog/"sources.cmake"]
    generated_files += [catalog/name for name in json.loads((catalog/"identity.json").read_text())["sources"] if name!="catalog.cpp"]
    write_json(stamp,{"identity":identity,"captures":str(captures.resolve()),
        "code_images":{p.name:digest(p) for p in images},
        "outputs":{p.name:digest(p) for p in generated_files},
        "qualification":"code discovery only; native acceptance requires a fresh strict run"})
    return catalog


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--work-root",required=True);p.add_argument("--bios",type=Path,required=True)
    p.add_argument("--captures",type=Path);p.add_argument("--jobs",type=int,default=2)
    p.add_argument("--port",type=int,default=45474)
    a=p.parse_args();print(prepare(work_root(a.work_root),a.bios.resolve(),jobs=a.jobs,port=a.port,captures=a.captures))


if __name__=="__main__":main()
