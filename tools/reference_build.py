# SPDX-License-Identifier: MIT
"""Reproducible reference tools and real-reset IPL generation, without old outputs."""
from __future__ import annotations
import argparse
import json
import os
from pathlib import Path
import shutil
import sys
from common import ROOT, digest, environment, run, work_root, write_json
from cpu_coverage import add_cpu_options, receipt_path
from service_selection import add_service_options, selection, variant_suffix
from native_identity import native_identity


# The SDK system-call handler. It replaces the generic exception handler the
# OS first copies to 0xC00 (which also ends in rfi) once every vector is set.
SYSCALL_HANDLER = bytes.fromhex("7d30faa6612a00087d50fba64c00012c7c0004ac7d30fba64c000064")


def validate_lowmem(data: bytes) -> None:
    if len(data) != 0x3000 or data[0xC00:0xC00 + len(SYSCALL_HANDLER)] != SYSCALL_HANDLER:
        raise ValueError("IPL did not install the low-memory system-call handler")


# The reset capture's guest-progress ceiling: the number of executed guest
# blocks (not time) after which a run that has not met its completion
# condition is reported as a failure. Both capture runs stop on their own
# condition long before it; the earlier recipe ran to this ceiling.
CAPTURE_BLOCK_CEILING = 5000000
HANDOFF_STOP = "gcn dispatch: stopped at BS1->BS2 handoff by GCN_STOP_AT_BS1_HANDOFF"
VECTORS_STOP = "gcn dispatch: stopped after the system-call vector was installed by GCN_STOP_AT_VECTORS"


def headless_capture_environment(base: dict) -> dict:
    """No window, audio device, controller, debugger, snapshot or pacing."""
    env = {name: value for name, value in base.items()
           if not name.startswith(("GCN_DEBUG", "GCN_SNAPSHOT", "GCN_COSIM", "GCN_THROTTLE", "GCN_TRIGGER",
                                   "GCN_GL", "GCN_VULKAN", "GCN_SRAM", "GCN_CARD", "SDL_"))}
    env.update(GCN_WINDOW="0", GCN_AUDIO="0", GCN_GX_BACKEND="software")
    return env


def require_stop(log: Path, line: str, condition: str) -> None:
    text = log.read_text(encoding="utf-8", errors="replace")
    if line not in text:
        raise ValueError(f"The reset capture did not reach {condition} within {CAPTURE_BLOCK_CEILING} guest blocks; "
                         f"see {log}")


def validate_handoff(data: bytes, descrambled: bytes) -> None:
    length = 0x16FFE0
    if len(data) < length or data[:length] != descrambled[0x820:0x820 + length]:
        raise ValueError("Real BS1 DMA differs from offline descramble")


class ReferenceBuild:
    def __init__(self, work: Path, jobs: int = 2, vulkan: bool = True, aurora: Path | None = None,
                 coverage: bool = True, native_gx: Path | None = None, lle=(),
                 dsp: str = "lle", dsp_aot_dir: Path | None = None, fast_title: Path | None = None,
                 fast_clang: Path | None = None, title_hook: Path | None = None,
                 direct_title: bool = False):
        self.work = work
        self.base = work / "reference"
        self.build = self.base / "build"
        self.logs = self.base / "logs"
        self.env = environment(work)
        self.jobs = jobs
        self.vulkan = vulkan
        self.aurora = aurora
        self.coverage = coverage
        self.native_required = not coverage
        self.native_gx = native_gx
        self.services = selection(bool(native_gx), lle)
        self.variant = variant_suffix(lle) if native_gx else ""
        if dsp not in ("lle","aot"):raise ValueError("DSP must be lle or aot")
        self.dsp=dsp
        self.dsp_aot_dir=dsp_aot_dir.resolve() if dsp_aot_dir else None
        self.fast_title=fast_title.resolve() if fast_title else None
        self.fast_clang=fast_clang.resolve() if fast_clang else None
        self.title_hook = title_hook.resolve() if title_hook else None
        self.direct_title = direct_title
        if self.fast_clang and not self.fast_title:
            raise ValueError("An alternate native compiler requires a native title module")
        if dsp=="aot":self.variant+="-dsp-aot"
        if self.title_hook:
            self.variant += "-title-hook"
        if self.direct_title:
            self.variant += "-direct-title"
        self.suffix = ".exe" if os.name == "nt" else ""
        self.cmake = shutil.which("cmake", path=self.env["PATH"])
        if not self.cmake:
            raise RuntimeError("CMake is required")

    def command(self, tag: str, args: list, env: dict | None = None, allow_failure=False):
        return run(args, env=env or self.env, log=self.logs / (tag + ".log"),
                   allow_failure=allow_failure)

    def configure(self, generated: Path | None = None, title: Path | None = None,
                  dol: Path | None = None, *, bootstrap=False):
        args = [self.cmake, "-S", ROOT, "-B", self.build, "-G", "Ninja",
                "-DGCNLLR_PROFILE=lle", "-DCMAKE_BUILD_TYPE=RelWithDebInfo",
                "-DGCN_DSP_LTO=ON", "-DGCN_GENERATED_BUILD_PROFILE=RELEASE",
                f"-DGCN_VULKAN={'ON' if self.vulkan else 'OFF'}",
                f"-DPython3_EXECUTABLE={sys.executable}",
                f"-DGCN_WITH_GENERATED={'ON' if generated else 'OFF'}"]
        args += [f"-DGCNLLR_STATIC_CPU={'OFF' if bootstrap or self.coverage else 'ON'}"]
        self.native_required = not (bootstrap or self.coverage)
        args += [f"-DGCNLLR_HOST={'NATIVE' if self.native_gx else 'AURORA' if self.aurora else 'REFERENCE'}"]
        args += [f"-DGCNLLR_DSP={self.dsp.upper()}",f"-DGCNLLR_DSP_AOT_DIR={self.dsp_aot_dir or ''}"]
        args += [f"-DGCNLLR_{group.upper()}={provider}" for group, provider in self.services.items()]
        if self.native_gx:
            args += [f"-DGCNLLR_NATIVE_GX_LIBRARY={self.native_gx}"]
        if self.aurora:
            args += [f"-DGCNLLR_DISPLAY_LIBRARY={self.aurora}"]
        if os.name == "nt":
            toolchain = Path(r"C:\msys64\mingw64\bin")
            args += [f"-DCMAKE_C_COMPILER={toolchain / 'gcc.exe'}",
                     f"-DCMAKE_CXX_COMPILER={toolchain / 'g++.exe'}",
                     f"-DCMAKE_MAKE_PROGRAM={toolchain / 'ninja.exe'}"]
        if generated:
            args += [f"-DGCN_GENERATED_DIR={generated}"]
            vector_receipt = self.base / ("vectors" if title else "vectors-bios") / "identity.json"
            args += [f"-DGCNLLR_VECTORS_DIR={vector_receipt.parent if vector_receipt.is_file() else ''}"]
        args += [f"-DGCN_TITLE_GENERATED_DIR={title or ''}", f"-DGCN_TITLE_DOL={dol or ''}"]
        args += [f"-DGCN_TITLE_NATIVE_HOOK={self.title_hook.as_posix() if title and self.title_hook else ''}"]
        args += [f"-DGCN_TITLE_DIRECT_DISPATCH={'ON' if title and self.direct_title else 'OFF'}"]
        boot_module = self.base / "bootmodules/module"
        args += [f"-DGCN_OVERLAY_GENERATED_DIR={boot_module if generated and title and (boot_module / 'overlay_module_tables.inc').is_file() else ''}"]
        rel_module = self.base / "rels"
        args += [f"-DGCNLLR_REL_DIR={rel_module if generated and title and (rel_module / 'sources.cmake').is_file() else ''}"]
        args += [f"-DGCNLLR_FAST_TITLE_DIR={self.fast_title or ''}"]
        args += [f"-DGCNLLR_FAST_TITLE_CLANG={self.fast_clang or ''}"]
        self.command("configure", args)

    def compile(self, target: str | None = None):
        native_before=None
        if target == "gcn_boot":
            cache = (self.build / "CMakeCache.txt").read_text()
            expected = f"GCNLLR_STATIC_CPU:BOOL={'ON' if self.native_required else 'OFF'}"
            if expected not in cache.splitlines():
                raise ValueError("Configure the requested CPU policy before compiling its runner/receipt")
            for group, provider in self.services.items():
                if f"GCNLLR_{group.upper()}:STRING={provider}" not in cache.splitlines():
                    raise ValueError("Configure the requested service composition before compiling its receipt")
            if f"GCNLLR_DSP:STRING={self.dsp.upper()}" not in cache.splitlines():
                raise ValueError("Configure the requested DSP provider before compiling its receipt")
            native_dir = next((line.split("=",1)[1] for line in cache.splitlines()
                               if line.startswith("GCNLLR_FAST_TITLE_DIR:PATH=")), "")
            configured_native = Path(native_dir).resolve() if native_dir else None
            if configured_native != self.fast_title:
                raise ValueError("Configure the requested native title module before compiling its receipt")
            compiler = next((line.split("=",1)[1] for line in cache.splitlines()
                             if line.startswith("GCNLLR_FAST_TITLE_CLANG:FILEPATH=")), "")
            if (Path(compiler).resolve() if compiler else None) != self.fast_clang:
                raise ValueError("Configure the requested native title compiler before compiling its receipt")
            hook = next((line.split("=", 1)[1] for line in cache.splitlines()
                         if line.startswith("GCN_TITLE_NATIVE_HOOK:FILEPATH=")), "")
            if (Path(hook).resolve() if hook else None) != self.title_hook:
                raise ValueError("Configure the requested native title hook before compiling its receipt")
            direct = "GCN_TITLE_DIRECT_DISPATCH:BOOL=ON" in cache.splitlines()
            if direct != self.direct_title:
                raise ValueError("Configure the requested title dispatch before compiling its receipt")
            if self.fast_title:native_before=native_identity(self.fast_title)
        args = [self.cmake, "--build", self.build, "--parallel", self.jobs]
        if target:
            args += ["--target", target]
        self.command("compile-" + (target or "all"), args)
        if target == "gcn_boot":
            if self.fast_title and native_identity(self.fast_title)!=native_before:
                raise ValueError("Native title identity changed during compilation; rebuild before recording a receipt")
            profile = "machine-native" if self.native_gx else "bios-aurora" if self.aurora else "reference"
            write_json(receipt_path(self.work, profile, not self.native_required, self.variant), {
                "profile": profile, "native_required": self.native_required,
                "executable": str(self.runner), "sha256": digest(self.runner),
                "generated_profile": "RELEASE", "dsp_lto": True,
                "runtime_lto": "GCNLLR_RUNTIME_LTO_ACTIVE:INTERNAL=ON" in cache.splitlines(),
                "services": self.services,
                "dsp_execution": self.dsp,
                "dsp_catalog": json.loads((self.dsp_aot_dir/"identity.json").read_text()) if self.dsp=="aot" else None,
                "timing_model": "instruction-derived; clock="+self.services["clock"],
                "native_gx": {"path": str(self.native_gx), "sha256": digest(self.native_gx)} if self.native_gx else None,
                "native_title_compiler": {"path": str(self.fast_clang), "sha256": digest(self.fast_clang),
                    "target": "x86_64-w64-windows-gnu", "optimization": "O3;ffp-contract=off"} if self.fast_clang else {"mode": "parent compiler"},
                "native_title_hook": {"path": str(self.title_hook), "sha256": digest(self.title_hook)}
                    if self.title_hook else None,
                "direct_title_dispatch": self.direct_title,
                "experimental_native_title": native_before})

    @property
    def runner(self) -> Path:
        name = "gcnllr-native" if self.native_gx else "gcnllr-bios-aurora" if self.aurora else "gcnllr-reference"
        name += self.variant
        if self.native_required:
            name += "-strict"
        return self.build / "reference/runtime" / (name + self.suffix)

    def generate(self, image: Path, output: Path, base: str, entry: str,
                 segments: list[tuple[str, Path]] | None = None):
        compiler = self.build / "reference/compiler" / ("dolrecomp" + self.suffix)
        args = [compiler, "--gamecube-ipl", image, output, "--base", base,
                "--entry", entry, "--chunk-instructions", "1024", "-j", self.jobs]
        for address, path in segments or []:
            args += ["--segment", address + ":" + str(path)]
        self.command("generate-" + output.name, args)
        headers = list(output.rglob("generated.h"))
        if len(headers) != 1:
            raise RuntimeError(f"Expected one generated IPL tree under {output}")
        return headers[0].parent

    def firmware(self, bios: Path, *, link=True):
        for name, size in (("ipl.bin", 2097152), ("dsp_rom.bin", 8192), ("dsp_coef.bin", 4096)):
            path = bios / name
            if not path.is_file() or path.stat().st_size != size:
                raise ValueError(f"Expected {name}: {size} bytes in {bios}")
        inputs = {name: digest(bios / name) for name in ("ipl.bin", "dsp_rom.bin", "dsp_coef.bin")}
        compiler = self.build / "reference/compiler" / ("dolrecomp" + self.suffix)
        identity = {"firmware": inputs, "compiler": digest(compiler), "bootstrap_version": 3,
                    "capture": {"ceiling_blocks": CAPTURE_BLOCK_CEILING, "stops": [HANDOFF_STOP, VECTORS_STOP]}}
        stamp = self.base / "ipl.json"
        if stamp.is_file():
            previous = json.loads(stamp.read_text())
            generated = Path(previous["generated"])
            captures = previous.get("captures", {})
            if (previous.get("identity") == identity and (generated / "generated.h").is_file() and captures and
                    all(Path(name).is_file() and digest(Path(name)) == sha for name, sha in captures.items())):
                from prepare_vectors import prepare
                compiler = self.build / "reference/compiler" / ("dolrecomp" + self.suffix)
                prepare(self.work, compiler, generated.parents[1] / "lowmem.bin", self.jobs,bios_only=True)
                if link:
                    self.configure(generated)
                    self.compile("gcn_boot")
                print("Reusing content-identified IPL generated tree")
                return
        generation = self.base / ("ipl-" + inputs["ipl.bin"][:12])
        generation.mkdir(parents=True, exist_ok=True)
        descrambled, payload = generation / "descr.bin", generation / "bs2.bin"
        self.command("descramble", [self.build / ("ipl_descramble" + self.suffix),
                                   bios / "ipl.bin", "-o", descrambled, "--bs2", payload])
        # Compile only BS1 first. Every subsequent instruction not in this tiny
        # module executes in the maintained interpreter, from the bytes BS1
        # actually DMA-loaded. This avoids the old circular stage-two build.
        bs1 = generation / "bs1.bin"
        bs1.write_bytes(descrambled.read_bytes()[0x100:0x800])
        bootstrap = self.generate(bs1, generation / "bootstrap", "0xFFF00100", "0xFFF00100")
        self.configure(bootstrap, bootstrap=True)
        self.compile("gcn_boot")
        handoff = generation / "handoff.bin"
        env = dict(headless_capture_environment(self.env), GCN_BOOT_BS1="1", GCN_BS1_REFERENCE=str(descrambled),
                   GCN_STOP_AT_BS1_HANDOFF="1",
                   GCN_DSP_ROM=str(bios / "dsp_rom.bin"), GCN_DSP_COEF=str(bios / "dsp_coef.bin"),
                   GCN_MEM_DUMP=f"0x81300000:0x1B0000:{handoff}",
                   GCN_INTERP_JOURNAL=str(generation / "bootstrap-misses.jsonl"))
        self.command("true-reset-handoff", [self.runner, bios / "ipl.bin", str(CAPTURE_BLOCK_CEILING)], env)
        require_stop(self.logs / "true-reset-handoff.log", HANDOFF_STOP, "the BS1 to BS2 handoff")
        validate_handoff(handoff.read_bytes(), descrambled.read_bytes())
        # The real reset boot installed stage two. Run it until it has installed
        # the exception vectors; never supply synthetic low-memory handlers.
        postdma, lowmem = generation / "postdma.bin", generation / "lowmem.bin"
        env.pop("GCN_STOP_AT_BS1_HANDOFF")
        env["GCN_STOP_AT_VECTORS"] = "1"
        env["GCN_MEM_DUMP"] = f"0x81200000:0x270000:{postdma};0x80000000:0x3000:{lowmem}"
        # The run ends when the firmware has installed its system-call vector,
        # its last exception vector; then the code and vectors are captured.
        self.command("true-reset-vectors", [self.runner, bios / "ipl.bin", str(CAPTURE_BLOCK_CEILING)], env,
                     allow_failure=True)
        require_stop(self.logs / "true-reset-vectors.log", VECTORS_STOP, "system-call vector installation")
        validate_lowmem(lowmem.read_bytes())
        actual_stage2 = postdma.read_bytes()[0x100000:0x100004]
        if actual_stage2 != handoff.read_bytes()[:4]:
            raise ValueError("Post-DMA stage two changed unexpectedly")
        generated = self.generate(postdma, generation / "complete", "0x81200000", "0x81200150",
                                  [("0x80000000", lowmem), ("0xFFF00100", bs1)])
        write_json(stamp, {"identity": identity, "generated": str(generated),
                           "real_bs1_dma": "passed", "installed_syscall_vector": "passed",
                           "runner": {"path": str(self.runner), "sha256": digest(self.runner)},
                           "captures": {str(path): digest(path) for path in (handoff, postdma, lowmem)},
                           "logs": {str(self.logs / name): digest(self.logs / name)
                                    for name in ("true-reset-handoff.log", "true-reset-vectors.log")}})
        from prepare_vectors import prepare
        compiler = self.build / "reference/compiler" / ("dolrecomp" + self.suffix)
        prepare(self.work, compiler, lowmem, self.jobs,bios_only=True)
        if link:
            self.configure(generated)
            self.compile("gcn_boot")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work-root", required=True)
    parser.add_argument("--bios", type=Path)
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--software", action="store_true")
    parser.add_argument("--aurora-library", type=Path)
    parser.add_argument("--native-gx-library", type=Path)
    add_cpu_options(parser)
    add_service_options(parser)
    parser.add_argument("--defer-runner", action="store_true", help=argparse.SUPPRESS)
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    build = ReferenceBuild(work_root(args.work_root), args.jobs, not args.software,
                           args.aurora_library, args.coverage, args.native_gx_library, args.lle,
                           args.dsp,args.dsp_aot_dir)
    if args.dsp=="aot" and not args.dsp_aot_dir:
        parser.error('Supply --dsp-aot-dir from the selected title DSP preparation')
    build.configure()
    build.compile()
    if args.bios:
        build.firmware(args.bios.resolve(), link=not args.defer_runner)


if __name__ == "__main__":
    main()
