# SPDX-License-Identifier: MIT
"""Build adapted graphics services only, using the pinned donor dependency graph."""
import argparse
import json
from pathlib import Path
import shutil
import subprocess
from aurora_build import compiler_environment
from common import ROOT, digest, run, work_root, write_json


def copy_runtime(directory: Path, destination: Path, graphics: str = "aurora") -> dict[str, str]:
    """Bundle the native service's runtime closure, including lazy shaders.

    CMake's executable DLL list does not include this service's private DLL
    imports. Its own post-build step puts those beside the service library.
    Never depend on another build directory being present on the host PATH.
    """
    if graphics=='software':
        service=directory/'gcnllr-software-gx'
        sources=[service/name for name in ('gcnllr-software-gx.dll','gcnllr-software-display-sdl.dll','SDL3.dll')]
    elif graphics=='aurora':
        service = directory / 'gcnllr-services'
        sources = [service / name for name in
            ('gcnllr-native-gx.dll','SDL3.dll','webgpu_dawn.dll','libpng16.dll','zlib1.dll')]
        dawn = directory / '_deps/dawn_prebuilt-src'
        cache = directory / 'CMakeCache.txt'
        if cache.is_file():
            for line in cache.read_text(encoding='utf-8').splitlines():
                key, separator, value = line.partition('=')
                if separator and key.split(':', 1)[0] == 'FETCHCONTENT_SOURCE_DIR_DAWN_PREBUILT' and value:
                    dawn = Path(value)
                    if not dawn.is_absolute():
                        dawn = directory / dawn
                    break
        sources += [dawn / 'bin' / name
                    for name in ('dxil.dll','dxcompiler.dll')]
    else:
        raise ValueError('Unknown graphics provider: '+graphics)
    destination.mkdir(parents=True,exist_ok=True)
    result = {}
    for source in sources:
        if not source.is_file(): raise FileNotFoundError('Missing native runtime dependency: ' + str(source))
        expected = digest(source)
        target = destination / source.name
        if not target.is_file() or digest(target) != expected:
            shutil.copyfile(source,target)
        if digest(target) != expected: raise RuntimeError('Native runtime copy differs: ' + str(target))
        result[source.name] = expected
    return result


def build(work: Path, jobs=2, backend="auto"):
    env=compiler_environment(work)
    cmake=shutil.which("cmake",path=env["PATH"])
    # This graph already has the donor's pinned Dawn/Aurora/frontend. It does
    # not build or invoke the BlueWake host for this target.
    directory=work / "native/app"
    dependency=work / "dependencies/recompcore"
    pins=json.loads((ROOT / "third_party/bluewake/config/dependencies.lock.json").read_text())
    recompcore=next(d for d in pins["dependencies"] if d["id"]=="recompcore")
    expected=recompcore.get("local_checkout",{}).get("sha",recompcore["sha"])
    if not dependency.exists():
        dependency.parent.mkdir(parents=True,exist_ok=True)
        run(["git","init",dependency],env=env,log=work/"native-services/logs/dependency-init.log")
        run(["git","-C",dependency,"remote","add","origin",recompcore["url"]],
            env=env,log=work/"native-services/logs/dependency-remote.log")
        run(["git","-C",dependency,"fetch","--depth","1","origin",expected],
            env=env,log=work/"native-services/logs/dependency-fetch.log")
        run(["git","-C",dependency,"checkout","--detach",expected],
            env=env,log=work/"native-services/logs/dependency-checkout.log")
    source_pin=subprocess.check_output(["git","-C",str(dependency),"rev-parse","HEAD"],text=True).strip()
    if source_pin!=expected:
        raise ValueError(f"Native services dependency differs from the donor pin: {source_pin} vs {expected}")
    configure=[cmake,"-S",ROOT/"third_party/bluewake/windows","-B",directory,"-G","Ninja",
         f"-DBLUEWAKE_RECOMPCORE={dependency}",f"-DFETCHCONTENT_BASE_DIR={directory/'_deps'}",
         f"-DCMAKE_PROJECT_TOP_LEVEL_INCLUDES={ROOT/'src/native_services/attach.cmake'}"]
    # This caller supplies stopped-writer epochs. Never inherit a threaded
    # setting left in the shared dependency graph by the newer machine build.
    configure += [f"-DGCNLLR_GPU_BACKEND={backend}","-DGCNLLR_RENDER_PIPELINE=retail","-DGCNLLR_VERTEX_PREPARATION=planned","-DGCNLLR_NATIVE_DRAW_SINK=OFF","-DGCNLLR_NATIVE_PIPELINE=OFF","-DGCNLLR_GX_FIFO_WORKER=OFF","-DGCNLLR_GX_COOPERATIVE_VI=OFF",
                  "-DGCNLLR_ASYNC_COPIES=OFF","-DGCNLLR_COMPOSED_SCANOUT=OFF","-DGCNLLR_RESIDENT_XFB=OFF","-DGCNLLR_SERVICE_STACK=coupled","-DGCNLLR_GX_SUBMISSION=segmented","-DGCNLLR_GX_COMPLETION=physical",
                  "-DGCNLLR_FIRMWARE_NATIVE_GX=OFF","-DGCNLLR_FIRMWARE_NATIVE_GX_DIR="]
    if not (directory/"CMakeCache.txt").is_file():
        configure += ["-DCMAKE_C_COMPILER=clang","-DCMAKE_CXX_COMPILER=clang++",
            "-DCMAKE_BUILD_TYPE=Release","-DCMAKE_C_FLAGS=-march=x86-64",
            "-DCMAKE_CXX_FLAGS=-march=x86-64","-DBUILD_TESTING=OFF",
            "-DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld -Wl,/OPT:REF -Wl,/OPT:ICF",
            "-DCMAKE_SHARED_LINKER_FLAGS=-fuse-ld=lld"]
    run(configure,
        env=env,log=work / "native-services/logs/configure.log")
    run([cmake,"--build",directory,"--target","gcnllr-native-gx","--parallel",jobs],
        env=env,log=work / "native-services/logs/build.log")
    library=directory / "gcnllr-services/gcnllr-native-gx.dll"
    if not library.is_file():
        raise RuntimeError("Native GX library is missing")
    for name in ("dxil.dll","dxcompiler.dll"):
        source=directory / "_deps/dawn_prebuilt-src/bin" / name
        if not source.is_file():
            raise FileNotFoundError(f"Pinned GPU shader runtime missing: {source}")
        destination=library.parent/name
        if not destination.is_file() or digest(destination)!=digest(source):
            shutil.copyfile(source,destination)
    write_json(work / "native-services/build.json",{
        "library":str(library),"sha256":digest(library),"dependency_commit":source_pin,
        "gpu_backend":backend,"render_pipeline":"retail","vertex_preparation":"planned",
        "role":"retail FIFO/GX/host service adapted to the real-IPL machine",
        "qualification":"unverified; requires GPU contract and actual BIOS/game runs"})
    return library


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work-root",required=True)
    parser.add_argument("--jobs",type=int,default=2)
    parser.add_argument("--backend",choices=("auto","d3d12","vulkan"),default="auto")
    args=parser.parse_args()
    print(build(work_root(args.work_root),args.jobs,args.backend))
