# SPDX-License-Identifier: MIT
"""Build upstream Aurora's native display at a fixed C ABI, independent of ModernGekko."""
from __future__ import annotations
import argparse
import json
import os
from pathlib import Path
import subprocess
import shutil
from common import ROOT, environment, run, work_root, write_json


def compiler_environment(work: Path) -> dict:
    from native_toolchain import select
    return select(environment(work))[0]



def build(work: Path, jobs: int) -> Path:
    env = compiler_environment(work)
    base = work / "aurora"
    cmake = shutil.which("cmake", path=env["PATH"])
    lock = json.loads((ROOT / "donors.lock.json").read_text())
    actual = subprocess.check_output(["git", "-C", ROOT / "third_party/aurora", "rev-parse", "HEAD"], text=True).strip()
    if actual != lock["aurora"]["commit"]:
        raise RuntimeError("Upstream Aurora pin mismatch")
    configure = [cmake, "-S", ROOT / "src/aurora", "-B", base / "build", "-G", "Ninja",
                 "-DCMAKE_BUILD_TYPE=Release", f"-DFETCHCONTENT_BASE_DIR={base / 'dependencies'}",
                 f"-DCMAKE_INSTALL_PREFIX={base / 'install'}"]
    if os.name == "nt":
        configure += ["-DCMAKE_C_COMPILER="+env["CC"], "-DCMAKE_CXX_COMPILER="+env["CXX"]]
    run(configure, env=env, log=base / "logs/configure.log")
    run([cmake, "--build", base / "build", "--parallel", jobs, "--target", "gcnllr-display"],
        env=env, log=base / "logs/build.log")
    library = base / "build" / ("gcnllr-display.dll" if os.name == "nt" else "libgcnllr-display.so")
    if not library.is_file():
        raise RuntimeError("Aurora display build produced no library")
    write_json(base / "build.json", {"aurora": actual, "abi": 2, "library": str(library),
                                    "role": "native display/input for real BIOS execution; not a GX HLE claim"})
    return library


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work-root", required=True)
    parser.add_argument("--jobs", type=int, default=2)
    args = parser.parse_args()
    print(build(work_root(args.work_root), args.jobs))


if __name__ == "__main__":
    main()
