# SPDX-License-Identifier: MIT
"""Build, run and inspect the fixed gcnllr execution profiles."""
from __future__ import annotations
import argparse
import importlib.util
import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import sys
import time
from common import ROOT, digest, environment, run, work_root, write_json
from cpu_coverage import add_cpu_options, receipt_path, summarize_journal
from service_selection import add_service_options, resolve_dsp, selection, variant_suffix
from dsp_coverage import summarize_journal as summarize_dsp_journal
from native_identity import add_native_options

MACHINE_PROFILES = ("reference", "bios-aurora", "machine-native")
PROFILES = (*MACHINE_PROFILES, "windwaker-comparison")


def request(port: int, /, command: str, **params):
    with socket.create_connection(("127.0.0.1", port), timeout=15) as sock:
        sock.settimeout(30)
        sock.sendall((json.dumps({"id": 1, "cmd": command, **params}) + "\n").encode())
        with sock.makefile("rb") as reader:
            response = reader.readline(8 * 1024 * 1024)
        if not response.endswith(b"\n"):
            raise RuntimeError("Incomplete or oversized debug response")
        decoded = json.loads(response)
        if not decoded.get("ok"):
            raise RuntimeError(decoded.get("error", "Debug command failed"))
        return decoded


def launch(args, work: Path, *, coordinate=None):
    env = environment(work, playback=args.playtest)
    paced=args.playtest or args.paced
    env["GCN_AUDIO_MUTE"]="0" if args.playtest else "1"
    if args.paced:
        env["GCN_AUDIO"]="1"
    env["GCN_PRESENT_STATS"]="1"
    if args.profile=="machine-native":
        env.setdefault("GCN_DEBUG_HISTORY","0")
    if not args.playtest and args.profile != "windwaker-comparison":
        env["SDL_WINDOW_ACTIVATE_WHEN_SHOWN"] = "0"
    data = work / "sessions" / args.session
    data.mkdir(parents=True, exist_ok=True)
    cpu_mode = "donor-managed"
    if args.profile in MACHINE_PROFILES:
        # Fail before boot when Windows reserves a requested diagnostics port.
        with socket.socket() as check:
            check.bind(("127.0.0.1",args.port))
        if not args.bios:
            raise ValueError("reference run requires --bios")
        bios = args.bios.resolve()
        services = selection(args.profile == "machine-native", args.lle)
        variant = variant_suffix(args.lle) if args.profile == "machine-native" else ""
        if args.dsp=="aot":variant+="-dsp-aot"
        receipt = receipt_path(work, args.profile, args.coverage, variant)
        machine = json.loads(receipt.read_text())
        if machine.get("dsp_execution") != args.dsp:
            raise ValueError("DSP provider differs from the requested build; rebuild first")
        if machine.get("services") != services:
            raise ValueError("Machine build receipt does not match the requested service composition; rebuild first")
        if machine["native_required"] != (not args.coverage):
            raise ValueError("CPU policy differs from the requested build; rebuild with the same --strict/--coverage option")
        executable = Path(machine["executable"])
        if digest(executable) != machine["sha256"]:
            raise ValueError("Machine executable differs from the completed build receipt; rebuild first")
        if args.profile == "machine-native":
            service = machine.get("native_gx")
            if not service or digest(Path(service["path"])) != service["sha256"]:
                raise ValueError("Native graphics service differs from the machine build receipt")
        write_json(data / "machine-build.json", machine)
        cpu_mode = "static-required" if machine["native_required"] else "native-first-fallback"
        stamp = json.loads((work / "reference/ipl.json").read_text())
        for firmware, expected in stamp["identity"]["firmware"].items():
            if digest(bios / firmware) != expected:
                raise ValueError(f"Firmware identity differs from compiled IPL: {firmware}")
        image = Path(stamp["generated"]).parents[1] / "descr.bin"
        env.update(GCN_BOOT_BS1="1", GCN_BS1_REFERENCE=str(image),
                   GCN_DSP_ROM=str(bios / "dsp_rom.bin"), GCN_DSP_COEF=str(bios / "dsp_coef.bin"),
                   GCN_SRAM_FILE=str(data / "SRAM.raw"), GCN_MEMCARD_A=str(data / "MemoryCardA.raw"),
                   GCN_WINDOW="1" if args.playtest else "0", GCN_THROTTLE="1" if paced else "0",
                   GCN_DEBUG_PORT=str(args.port), GCN_RTC_FIXED="803433600",
                   GCN_INTERP_JOURNAL=str(data / "native-misses.jsonl"),
                   GCN_INTERP_LOG_NATIVE_MISSES="1",
                   GCN_DSP_AOT_CAPTURE=str(data/"dsp-code"),
                   GCN_DSP_AOT_JOURNAL=str(data/"dsp-aot.jsonl"),
                   GCN_GX_BACKEND="vulkan" if args.gpu else "software")
        if args.playtest:
            env.pop("GCN_RTC_FIXED", None)
            env["GCN_RTC_HOST"] = "1"
        (data / "pages").mkdir(exist_ok=True)
        env["GCN_INTERP_BLOB_DIR"] = str(data / "pages")
        if not args.playtest:
            capture = data / "audio.wav"
            if capture.exists():
                raise FileExistsError(f"Use a fresh session to preserve audio evidence: {capture}")
            env["GCN_AUDIO_CAPTURE"] = str(capture)
        if args.disc:
            env["GCN_DISC"] = str(args.disc.resolve())
        if args.profile in ("bios-aurora", "machine-native"):
            cache_name = "native-services/cache" if args.profile == "machine-native" else "aurora/cache"
            display_data, display_cache = data / "display", work / cache_name
            display_data.mkdir(parents=True, exist_ok=True)
            display_cache.mkdir(parents=True, exist_ok=True)
            env.update(GCN_WINDOW="1", GCNLLR_BACKGROUND="0" if args.playtest else "1",
                       GCNLLR_DISPLAY_DATA=str(display_data), GCNLLR_DISPLAY_CACHE=str(display_cache))
            if args.profile=="machine-native":
                env["GCNLLR_FRAME_TIMES"]=str(data/"frame-times.csv")
        command = [executable, bios / "ipl.bin", "0"]
        cwd = work
    else:
        base = work / "native"
        executable = base / "BlueWake/BlueWake.exe"
        if not args.disc:
            raise ValueError("windwaker-comparison run requires --disc")
        env.update(BLUEWAKE_DATA_DIR=str(data), BLUEWAKE_NO_DIALOG="1",
                   BLUEWAKE_DOL=str(base / "game/main.dol"), BLUEWAKE_RELS_DIR=str(base / "game/rels"),
                   BLUEWAKE_DISC=str(args.disc.resolve()), BLUEWAKE_MAX_RETRACES=str(args.retraces),
                   BLUEWAKE_WALL_PACE="1" if args.playtest else "0", BLUEWAKE_PLAYER_PROBE="1",
                   DOL_AURORA_FRAME_INTERP="0")
        if args.bios:
            env.update(BLUEWAKE_DSP_IROM=str(args.bios.resolve() / "dsp_rom.bin"),
                       BLUEWAKE_DSP_COEF=str(args.bios.resolve() / "dsp_coef.bin"))
        if not args.gpu and not args.playtest:
            env["BLUEWAKE_RENDERER"] = "headless"
        elif not args.playtest:
            env.update(BLUEWAKE_CAPTURE_OPENING_FRAME=str(data / "gameplay.ppm"),
                       BLUEWAKE_CAPTURE_PLAYER_READY="1")
        if args.opening:
            spec = importlib.util.spec_from_file_location("donor_builder", ROOT / "third_party/bluewake/scripts/windows/build.py")
            donor = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(donor)
            # Use the donor's public input-playback fixture, not success flags.
            confirms = [f"{n}:0x0100:2" for n in range(17800, 22001, 150)]
            env.update(BLUEWAKE_PAD_BUTTONS="0x0100", BLUEWAKE_PAD_PULSE_ON_TITLE_READY="1",
                       BLUEWAKE_PAD_PULSE_LENGTH="2", BLUEWAKE_PAD_CONFIRM_EVENT="any",
                       BLUEWAKE_PAD_SCRIPT=",".join(confirms + donor.Builder.TRAINING_RUN))
        command = [executable, "--disc", args.disc.resolve(), "--module", base / "BlueWake/gGZLE01_recomp.dll",
                   "--no-smooth", "--no-mouse-camera", "--aspect", "4:3", "--window", "800x600", "--scale", "1"]
        cwd = executable.parent
    if not executable.is_file():
        raise FileNotFoundError(f"Build {args.profile} first: missing {executable}")
    write_json(data / "session.json", {"profile": args.profile, "command": list(map(str, command)),
                                      "boot_route": "donor-direct-title" if args.profile == "windwaker-comparison" else "real-ipl",
                                      "playback": args.playtest,
                                      "paced": paced,"output_muted":not args.playtest,
                                      "host_priority": "normal" if paced else "below-normal",
                                      "headless": args.profile not in ("bios-aurora", "machine-native") and not args.gpu and not args.playtest,
                                      "cpu_mode": cpu_mode,
                                      "services": machine["services"] if args.profile in MACHINE_PROFILES else None,
                                      "dsp_execution": args.dsp if args.profile in MACHINE_PROFILES else None,
                                      "timing_model": machine.get("timing_model", "unrecorded") if args.profile in MACHINE_PROFILES else "donor-managed",
                                      "detailed_history":not env.get("GCN_DEBUG_HISTORY","1").startswith("0"),
                                      "requested_low_power_gpu":env.get("GCNLLR_GPU_LOW_POWER","0"),
                                      "qualification": "unverified"})
    print(f"Session: {data}; log: {data / 'run.log'}", flush=True)
    start = time.monotonic()
    with (data / "run.log").open("wb") as output:
        process = subprocess.Popen(list(map(str, command)), env=env, cwd=cwd, stdout=output,
                                   stderr=subprocess.STDOUT,
                                   creationflags=getattr(subprocess, "NORMAL_PRIORITY_CLASS" if paced else
                                                         "BELOW_NORMAL_PRIORITY_CLASS", 0))
        try:
            if coordinate is not None:
                coordinate(process, data)
            while process.poll() is None:
                try:
                    process.wait(timeout=15)
                except subprocess.TimeoutExpired:
                    print(f"Session {args.session}: {time.monotonic()-start:.0f}s; PID {process.pid}", flush=True)
                if args.duration and time.monotonic() - start >= args.duration and process.poll() is None:
                    if args.profile != "windwaker-comparison":
                        request(args.port, "quit")
                        process.wait(timeout=30)
                    else:
                        process.terminate()
                        process.wait(timeout=30)
                    break
        except BaseException:
            if process.poll() is None:
                process.terminate()
                process.wait()
            raise
    result = {"returncode": process.returncode, "wall_seconds": time.monotonic()-start,
              "qualification": "unverified; review frames, liveness, audio and route evidence"}
    if args.profile in MACHINE_PROFILES:
        summary = summarize_journal(data / "native-misses.jsonl")
        write_json(data / "native-misses-summary.json", summary)
        result["cpu_execution"] = {"mode": cpu_mode, **{k: summary[k] for k in
            ("journal_complete", "interpreter_instructions", "unique_native_misses", "zero_fallback")}}
        print(f"CPU {cpu_mode}: interpreter instructions={summary['interpreter_instructions']}; "
              f"unique native misses={summary['unique_native_misses']}; journal complete={summary['journal_complete']}", flush=True)
        if args.dsp=="aot":
            dsp=summarize_dsp_journal(data/"dsp-aot.jsonl")
            write_json(data/"dsp-aot-summary.json",dsp)
            result["dsp_execution"]={"mode":"aot",**dsp}
            print(f"DSP AOT: native={dsp['native_instructions']}; interpreter={dsp['interpreter_instructions']}; "
                  f"unique misses={dsp['unique_misses']}; journal complete={dsp['journal_complete']}",flush=True)
    write_json(data / "result.json", result)
    print(f"Exited {process.returncode}; evidence: {data}", flush=True)
    if process.returncode:
        raise SystemExit(process.returncode)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    inspect = commands.add_parser("inspect")
    inspect.add_argument("--profile", choices=PROFILES)
    build = commands.add_parser("build")
    build.add_argument("profile", nargs="?", choices=PROFILES, default="machine-native")
    build.add_argument("--work-root", required=True)
    build.add_argument("--bios", type=Path)
    build.add_argument("--disc", type=Path)
    build.add_argument("--jobs", type=int, default=2)
    build.add_argument("--title", choices=("windwaker",))
    add_native_options(build)
    add_cpu_options(build)
    add_service_options(build, default_dsp=None)
    test = commands.add_parser("test")
    test.add_argument("--work-root", required=True)
    launch_parser = commands.add_parser("run")
    launch_parser.add_argument("profile", nargs="?", choices=PROFILES, default="machine-native")
    launch_parser.add_argument("--work-root", required=True)
    launch_parser.add_argument("--bios", type=Path)
    launch_parser.add_argument("--disc", type=Path)
    launch_parser.add_argument("--session", default="default")
    launch_parser.add_argument("--port", type=int, default=4381)
    launch_parser.add_argument("--duration", type=int, default=0)
    launch_parser.add_argument("--retraces", type=int, default=23000)
    launch_parser.add_argument("--opening", action="store_true")
    launch_parser.add_argument("--gpu", action="store_true")
    launch_parser.add_argument("--playtest", action="store_true")
    launch_parser.add_argument("--paced", action="store_true",help="Automated real-clock/device-audio QA with the audio session muted")
    add_cpu_options(launch_parser)
    add_service_options(launch_parser, default_dsp=None)
    misses = commands.add_parser("misses", help="Summarize a session's missing native code and captured pages")
    misses.add_argument("--work-root", required=True)
    misses.add_argument("--session", required=True)
    probe = commands.add_parser("probe")
    probe.add_argument("debug_command")
    probe.add_argument("--port", type=int, default=4381)
    probe.add_argument("--params", type=json.loads, default={})
    probe.add_argument("--field", action="append", default=[], metavar="NAME=VALUE")
    args = parser.parse_args()
    if args.command in ("build","run"):
        args.dsp=resolve_dsp(args.profile,args.dsp)
    if args.command == "inspect":
        files = [ROOT / "profiles" / (args.profile + ".json")] if args.profile else sorted((ROOT / "profiles").glob("*.json"))
        print(json.dumps([json.loads(path.read_text()) for path in files], indent=2))
        return
    if args.command == "probe":
        for field in args.field:
            key, sep, value = field.partition("=")
            if not sep or not key:
                parser.error("--field requires NAME=VALUE")
            try:
                value = int(value, 0)
            except ValueError:
                pass
            args.params[key] = value
        print(json.dumps(request(args.port, args.debug_command, **args.params), indent=2))
        return
    work = work_root(args.work_root)
    env = environment(work)
    if args.command in ("run", "misses") and (Path(args.session).name != args.session or args.session in (".", "..")):
        parser.error("--session must be a simple directory name")
    if args.command == "misses":
        data = work / "sessions" / args.session
        summary = summarize_journal(data / "native-misses.jsonl")
        write_json(data / "native-misses-summary.json", summary)
        print(json.dumps(summary, indent=2))
        return
    if args.command == "build":
        selection(args.profile == "machine-native", args.lle)
        if args.profile in ("bios-aurora", "machine-native") and not args.bios:
            parser.error("A native machine build requires --bios for the real firmware route")
        if args.title and (not args.bios or not args.disc or args.profile == "windwaker-comparison"):
            parser.error("--title requires a BIOS profile, --bios and --disc")
        if args.native_title and not args.title:
            parser.error("--native-title requires --title for the integrated retail boot build")
        if args.native_title_clang and not args.native_title:
            parser.error("--native-title-clang requires --native-title")
        if not args.coverage and args.profile == "windwaker-comparison":
            parser.error("--strict applies only to the machine CPU build")
        script = "native_build.py" if args.profile == "windwaker-comparison" else "reference_build.py"
        command = [sys.executable, ROOT / "tools" / script, "--work-root", work, "--jobs", args.jobs]
        if args.profile != "windwaker-comparison":
            if args.title:
                command += ["--defer-runner"]
            command += ["--coverage" if args.coverage else "--strict"]
            for group in args.lle:
                command += ["--lle", group]
            command += ["--dsp",args.dsp]
            if args.dsp_aot_dir:command += ["--dsp-aot-dir",args.dsp_aot_dir]
            if args.bios:
                command += ["--bios", args.bios]
            if args.profile == "bios-aurora":
                from aurora_build import build as build_display
                library = build_display(work, args.jobs)
                command += ["--aurora-library", library]
            elif args.profile == "machine-native":
                from native_services_build import build as build_services
                library = build_services(work, args.jobs)
                command += ["--native-gx-library", library]
        else:
            if not args.disc:
                parser.error("windwaker-comparison requires --disc")
            command += ["--disc", args.disc, "--out", work / "native"]
        subprocess.run(list(map(str, command)), env=env, check=True)
        if args.title:
            if args.profile == "windwaker-comparison" or not args.disc:
                parser.error("--title windwaker requires a BIOS profile and --disc")
            command = [sys.executable, ROOT / "tools/title_build.py", "--work-root", work,
                       "--disc", args.disc, "--jobs", args.jobs]
            if args.profile == "bios-aurora":
                command += ["--aurora-library", library]
            elif args.profile == "machine-native":
                command += ["--native-gx-library", library]
            command += ["--coverage" if args.coverage else "--strict"]
            for group in args.lle:
                command += ["--lle", group]
            command += ["--dsp",args.dsp]
            if args.dsp_aot_dir:command += ["--dsp-aot-dir",args.dsp_aot_dir]
            if args.native_title:command += ["--native-title",args.native_title]
            if args.native_title_clang:command += ["--native-title-clang",args.native_title_clang]
            subprocess.run(list(map(str, command)), env=env, check=True)
    elif args.command == "test":
        ctest = shutil.which("ctest", path=env["PATH"])
        run([ctest, "--test-dir", work / "reference/build", "--output-on-failure"], env=env,
            log=work / "reference/logs/ctest.log")
        print((work / "reference/logs/ctest.log").read_text())
    elif args.command == "run":
        selection(args.profile == "machine-native", args.lle)
        if not args.coverage and args.profile == "windwaker-comparison":
            parser.error("--strict applies only to the machine CPU build")
        if args.paced and args.profile=="windwaker-comparison":
            parser.error("--paced is for integrated machine profiles")
        launch(args, work)


if __name__ == "__main__":
    main()
