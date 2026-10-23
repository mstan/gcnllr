# SPDX-License-Identifier: MIT
"""Use the pinned donor's real builder with all bulk output redirected."""
from __future__ import annotations
import argparse
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import sys
from common import ROOT, digest, environment, work_root, write_json


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--disc", required=True, type=Path)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--work-root", required=True)
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--source-only", action="store_true")
    args = parser.parse_args()
    work = work_root(args.work_root)
    out = work_root(args.out)
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    os.environ.update(environment(work))
    if os.name == "nt":
        # MSVC ABI builds must not discover MinGW's CRT headers or zlib.
        vs_tools = Path(r"C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake")
        preferred = [Path(r"C:\Program Files\CMake\bin"), vs_tools / "Ninja"]
        inherited = [p for p in os.environ["PATH"].split(os.pathsep) if "msys64" not in p.lower()]
        os.environ["PATH"] = os.pathsep.join([str(p) for p in preferred if p.is_dir()] + inherited)
    donor = ROOT / "third_party/bluewake"
    lock = json.loads((ROOT / "donors.lock.json").read_text())
    expected = lock["bluewake"]["commit"]
    actual = subprocess.check_output(["git", "-C", str(donor), "rev-parse", "HEAD"], text=True).strip()
    if actual != expected:
        raise RuntimeError(f"BlueWake pin mismatch: expected {expected}, got {actual}")
    # No donor-source monkeypatches: subclass its builder at its existing boundary.
    spec = importlib.util.spec_from_file_location("gcnllr_bluewake_builder", donor / "scripts/windows/build.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    upstream = module.Builder

    class Builder(upstream):
        def __init__(self, options):
            super().__init__(options)
            self.recompcore = work / "dependencies/recompcore"

        def run(self, name, command, **kwargs):
            if name == "dolrecomp-configure":
                # The input is an uncompressed ISO. Optional host zlib is not
                # needed, and a MinGW zlib is incompatible with clang-cl.
                command = [*command, "-DCMAKE_DISABLE_FIND_PACKAGE_ZLIB=ON"]
            if name == "app-configure":
                command = [*command, f"-DBLUEWAKE_RECOMPCORE={self.recompcore}"]
            return super().run(name, command, **kwargs)

    module.Builder = Builder
    sys.argv = [str(spec.origin), str(args.disc.resolve()), "--out", str(out),
                "--jobs", str(args.jobs), "--no-train", "--no-app-pgo", "--no-mods",
                "--march", "x86-64", "--console"]
    if args.source_only:
        sys.argv.append("--source-only")
    write_json(out / "gcnllr-build.json", {
        "profile": "windwaker-comparison", "bluewake": actual,
        "disc_sha256": digest(args.disc), "interpolation": False,
        "gameplay_mods": False, "native_host_isa": "x86-64",
        "boot_route": "donor-direct-title", "qualification": "unverified"})
    module.main()
    receipt = json.loads((out / "gcnllr-build.json").read_text())
    receipt["build_completed"] = True
    write_json(out / "gcnllr-build.json", receipt)


if __name__ == "__main__":
    main()
