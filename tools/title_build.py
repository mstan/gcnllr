# SPDX-License-Identifier: MIT
"""Add the verified native Wind Waker DOL to the real IPL/device build."""
import argparse
import json
from pathlib import Path
from common import ROOT, digest, work_root, write_json
from reference_build import ReferenceBuild
from cpu_coverage import add_cpu_options
from service_selection import add_service_options
from native_identity import add_native_options

DISC_SHA256 = "ec2d4ee790f48bee3d4c10feed166370df895f474e8db3f9af3b16ee001436df"
DOL_SHA256 = "680e347ef8c77739165908cc6a375e5af714f354494daca17a1c34e53c275bec"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work-root", required=True)
    parser.add_argument("--disc", type=Path, required=True)
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--aurora-library", type=Path)
    parser.add_argument("--native-gx-library", type=Path)
    add_cpu_options(parser)
    add_service_options(parser)
    add_native_options(parser)
    args = parser.parse_args()
    work = work_root(args.work_root)
    build = ReferenceBuild(work, args.jobs, aurora=args.aurora_library, coverage=args.coverage,
                           native_gx=args.native_gx_library, lle=args.lle,dsp=args.dsp,dsp_aot_dir=args.dsp_aot_dir,
                           fast_title=args.native_title,fast_clang=args.native_title_clang)
    stamp = json.loads((work / "reference/ipl.json").read_text())
    if digest(args.disc) != DISC_SHA256:
        raise ValueError("This pilot requires the exact GZLE01 revision 0 disc identity")
    base = work / "reference/windwaker"
    dol = base / "extracted/sys/main.dol"
    compiler = build.build / "reference/compiler" / ("dolrecomp" + build.suffix)
    if not dol.is_file() or digest(dol) != DOL_SHA256:
        build.command("extract-windwaker", [compiler, "extract", "--native-only", args.disc.resolve(), base / "extracted"])
    if digest(dol) != DOL_SHA256:
        raise ValueError("Extracted Wind Waker DOL identity differs")
    from prepare_apploader import prepare
    prepare(work, compiler, dol.parent / "apploader.img", args.jobs)
    generated = base / "native/generated"
    receipt = base / "title.json"
    identity = {"disc": DISC_SHA256, "dol": DOL_SHA256, "compiler": digest(compiler)}
    prior = json.loads(receipt.read_text()) if receipt.is_file() else {}
    if prior.get("identity") != identity or not (generated / "generated.h").is_file():
        build.command("generate-windwaker", [compiler, "--gamecube", dol, base / "native",
                                             "--chunk-instructions", "1024", "-j", args.jobs])
    if not (generated / "generated.h").is_file():
        raise RuntimeError("No generated title module")
    from prepare_rels import prepare as prepare_rels
    prepare_rels(work, compiler, base / "extracted/files", args.jobs)
    build.configure(Path(stamp["generated"]), generated, dol)
    build.compile("gcn_boot")
    write_json(receipt, {"identity": identity, "generated": str(generated),
                         "boot_route": "real-ipl-di-apploader-title", "qualification": "unverified",
                         "rel_coverage": "415 disc-derived native REL modules; runtime routes require qualification"})


if __name__ == "__main__":
    main()
