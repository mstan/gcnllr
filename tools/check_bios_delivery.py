# SPDX-License-Identifier: MIT
"""Measure BIOS guest cadence and real audio delivery without pausing it."""
from __future__ import annotations
import argparse
import csv
import math
import shutil
import statistics
import time
from pathlib import Path
from PIL import Image
from common import digest,work_root,write_json
from gcnllr import launch,request
from service_selection import add_service_options


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work-root",required=True)
    parser.add_argument("--bios",type=Path,required=True)
    parser.add_argument("--session",required=True)
    parser.add_argument("--port",type=int,default=45472)
    parser.add_argument("--seconds",type=float,default=30)
    parser.add_argument("--root-seconds",type=float,help="Measure the cube separately when focusing on a longer card interval")
    parser.add_argument("--playtest",action="store_true",help="Use a normal visible window and normal audio for interactive QA")
    parser.add_argument("--all-screens",action="store_true",help="Also measure Options, Sound and Calendar; --root-seconds applies to these intervals")
    parser.add_argument("--defer-captures",action="store_true",help="Capture only the final screen after timing; avoids screenshot/file I/O between live intervals")
    parser.add_argument("--fail-fast",action="store_true",help="Stop cleanly after an audio failure, retaining counters and complete native journals")
    parser.add_argument("--card-fixture",type=Path,help="Copy a native card into the fresh test session; never write the source card")
    add_service_options(parser)
    args=parser.parse_args()
    root_seconds=args.seconds if args.root_seconds is None else args.root_seconds
    if any(not math.isfinite(s) or s<10 for s in (args.seconds,root_seconds)):
        parser.error("Measure at least ten finite seconds per screen")
    if Path(args.session).name!=args.session or args.session in (".",".."):
        parser.error("--session must be a simple directory name")
    work=work_root(args.work_root);data=work/"sessions"/args.session
    if data.exists():raise FileExistsError(data)
    if args.card_fixture:
        fixture=args.card_fixture.resolve(strict=True)
        if fixture.stat().st_size not in (512*1024,1024*1024,2*1024*1024,4*1024*1024,8*1024*1024,16*1024*1024):
            parser.error("--card-fixture must be a supported raw GameCube card size")
        data.mkdir()
        shutil.copyfile(fixture,data/"MemoryCardA.raw")
        write_json(data/"card-fixture.json",{"source":str(fixture),"sha256":digest(fixture),"copy_sha256":digest(data/"MemoryCardA.raw")})
    measurements={}

    def coordinate(process,session):
        def states():
            started=time.perf_counter_ns()
            result={key:request(args.port,key) for key in ("execution_state","present_state","audio_state","xfb_pub_count")}
            result["host_time_ns"]=(started+time.perf_counter_ns())//2
            return result
        def wait_field(field):
            deadline=time.monotonic()+120
            while True:
                if process.poll() is not None:raise RuntimeError("BIOS exited during measurement")
                try:
                    if request(args.port,"present_state")["vi_fields"]>=field:return
                except OSError:pass
                if time.monotonic()>deadline:raise TimeoutError(f"BIOS did not reach field {field}")
                time.sleep(.2)
        def measure(label,seconds):
            samples=[states()];deadline=time.monotonic()+seconds;progress=time.monotonic()+30
            while time.monotonic()<deadline:
                time.sleep(min(2,max(0,deadline-time.monotonic())))
                samples.append(states())
                if args.fail_fast and time.monotonic()>=deadline-seconds+10 and any(
                    samples[-1]["audio_state"][key] for key in ("underruns","dropped_frames")):
                    break
                if time.monotonic()>=progress:
                    last=samples[-1];first=samples[0];elapsed=(last["host_time_ns"]-first["host_time_ns"])/1e9
                    print(f'{label}: {elapsed:.0f}s, {(last["present_state"]["vi_fields"]-first["present_state"]["vi_fields"])/elapsed:.3f} VI Hz, '
                        f'{last["audio_state"]["underruns"]-first["audio_state"]["underruns"]} underruns',flush=True)
                    progress=time.monotonic()+30
            first,last=samples[0],samples[-1]
            elapsed=(last["host_time_ns"]-first["host_time_ns"])/1e9
            audio_first,audio_last=first["audio_state"],last["audio_state"]
            if not audio_last["device_open"] or audio_last["output_muted"]==args.playtest:
                raise AssertionError("Pacing QA needs a real audio device with the requested output volume")
            for sample in samples:
                e=sample["execution_state"]
                assert e["interpreter_instructions"]==e["unique_native_misses"]==0,e
                if args.dsp=="aot":assert e["dsp_native_instructions"]>0 and e["dsp_interpreter_instructions"]==e["dsp_native_misses"]==0,e
            metrics={"seconds":elapsed,"vi_hz":(last["present_state"]["vi_fields"]-first["present_state"]["vi_fields"])/elapsed,
                "xfb_hz":(last["xfb_pub_count"]["generation"]-first["xfb_pub_count"]["generation"])/elapsed,
                "cpu_ms_per_field":(last["execution_state"]["host_thread_cpu_ns"]-first["execution_state"]["host_thread_cpu_ns"])/1e6/
                    (last["present_state"]["vi_fields"]-first["present_state"]["vi_fields"]),
                "audio_frames_hz":(audio_last["frames_received"]-audio_first["frames_received"])/elapsed,
                "audio_signal_hz":(audio_last["audible_frames"]-audio_first["audible_frames"])/elapsed,
                **{key:audio_last[key]-audio_first[key] for key in ("underruns","dropped_frames","wait_milliseconds")}}
            metrics["total_underruns"]=audio_last["underruns"]
            metrics["total_dropped_frames"]=audio_last["dropped_frames"]
            measurements[label]={"metrics":metrics,"samples":samples,"requested_seconds":seconds}
            write_json(session/"delivery.json",measurements)
            print(f"{label}: {metrics}",flush=True)
            if not args.defer_captures: capture(label)
            return not (args.fail_fast and (audio_last["underruns"] or audio_last["dropped_frames"]))
        def capture(label):
            request(args.port,"screenshot",path=str(session/(label+".ppm")))
            with Image.open(session/(label+".ppm")) as im:im.save(session/(label+".png"))
        wait_field(900)
        if not measure("root",root_seconds):
            if args.defer_captures:capture("root")
            request(args.port,"quit");return
        if args.all_screens:
            from check_bios_composition import INPUTS,CAPTURES
            route=[];previous=CAPTURES[0][0]
            for target,label in CAPTURES[1:]:
                anchor=request(args.port,"input_schedule_state")["field"]+30
                for field,x,y,buttons in INPUTS:
                    if previous<field<=target:
                        action=dict(field=anchor+field-previous,stick_x=x,stick_y=y,buttons=buttons)
                        request(args.port,"input_schedule",**action);route.append(action)
                wait_field(anchor+target-previous)
                write_json(session/"delivery-route.json",{"inputs":route,"settings_changed":False,"source":"fixed BIOS route shifted between live measurement intervals"})
                if not measure(label,args.seconds if label=="card" else root_seconds):break
                previous=target
        else:
            field=request(args.port,"input_schedule_state")["field"]+30
            for delta,x,y,buttons in ((0,128,28,0),(10,128,128,0),(150,128,128,0x100),(160,128,128,0)):
                request(args.port,"input_schedule",field=field+delta,stick_x=x,stick_y=y,buttons=buttons)
            wait_field(field+360);measure("card",args.seconds)
        if args.defer_captures:capture(next(reversed(measurements)))
        request(args.port,"quit")

    run_args=argparse.Namespace(profile="machine-native",coverage=False,lle=args.lle,dsp=args.dsp,
        bios=args.bios.resolve(),disc=None,playtest=args.playtest,paced=True,gpu=True,session=args.session,port=args.port,duration=0)
    launch(run_args,work,coordinate=coordinate)
    rows=list(csv.DictReader((data/"frame-times.csv").open()))
    for label,item in measurements.items():
        first,last=item["samples"][0]["host_time_ns"],item["samples"][-1]["host_time_ns"]
        stamps=[int(row["time_ns"]) for row in rows if first<=int(row["time_ns"])<=last]
        intervals=[(b-a)/1e6 for a,b in zip(stamps,stamps[1:])]
        if not intervals:raise AssertionError("No advancing host presentation evidence")
        metrics=item["metrics"]
        metrics.update(mean_frame_ms=statistics.mean(intervals),p99_frame_ms=sorted(intervals)[int(.99*(len(intervals)-1))],
            max_frame_ms=max(intervals),gaps_over_25ms=sum(v>25 for v in intervals))
        item["qualification"]="passed exercised interval" if 59.5<=metrics["vi_hz"]<=60.5 and 59.5<=metrics["xfb_hz"]<=60.5 and 31000<=metrics["audio_frames_hz"]<=33000 and metrics["audio_signal_hz"]>1000 and not any(
            metrics[k] for k in ("total_underruns","total_dropped_frames","gaps_over_25ms")) else "failed"
    end=next(reversed(measurements.values()))["samples"][-1]["host_time_ns"]
    stamps=[int(row["time_ns"]) for row in rows if int(row["time_ns"])<=end]
    intervals=[(b-a)/1e6 for a,b in zip(stamps,stamps[1:])]
    whole={"scope":"first actual VI presentation through the final measured endpoint; includes boot and navigation",
        "diagnostic_captures_deferred":args.defer_captures,"presents":len(stamps),
        "max_frame_ms":max(intervals),"gaps_over_25ms":sum(v>25 for v in intervals)}
    # Deferred captures make the complete boot/navigation interval meaningful;
    # the usual per-screen images otherwise introduce diagnostic pauses.
    whole["qualification"]="passed exercised interval" if args.defer_captures and not whole["gaps_over_25ms"] and all(
        item["qualification"]=="passed exercised interval" for item in measurements.values()) else "not passed"
    write_json(data/"delivery-run.json",whole)
    write_json(data/"delivery.json",measurements)
    print({label:item["qualification"] for label,item in measurements.items()},flush=True)
    if any(item["qualification"]=="failed" for item in measurements.values()) or (args.defer_captures and whole["qualification"]!="passed exercised interval"):raise SystemExit(1)


if __name__=="__main__":main()
