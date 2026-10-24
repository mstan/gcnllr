# SPDX-License-Identifier: MIT
"""Measure BIOS guest cadence and real muted audio delivery without pausing it."""
from __future__ import annotations
import argparse
import csv
import statistics
import time
from pathlib import Path
from PIL import Image
from common import work_root,write_json
from gcnllr import launch,request
from service_selection import add_service_options


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work-root",required=True)
    parser.add_argument("--bios",type=Path,required=True)
    parser.add_argument("--session",required=True)
    parser.add_argument("--port",type=int,default=45472)
    parser.add_argument("--seconds",type=float,default=30)
    add_service_options(parser)
    args=parser.parse_args()
    if args.seconds<10:parser.error("Measure at least ten seconds per screen")
    if Path(args.session).name!=args.session or args.session in (".",".."):
        parser.error("--session must be a simple directory name")
    work=work_root(args.work_root);data=work/"sessions"/args.session
    if data.exists():raise FileExistsError(data)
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
        def measure(label):
            samples=[states()];deadline=time.monotonic()+args.seconds
            while time.monotonic()<deadline:
                time.sleep(min(2,max(0,deadline-time.monotonic())))
                samples.append(states())
            first,last=samples[0],samples[-1]
            elapsed=(last["host_time_ns"]-first["host_time_ns"])/1e9
            audio_first,audio_last=first["audio_state"],last["audio_state"]
            if not audio_last["device_open"] or not audio_last["output_muted"]:
                raise AssertionError("Automated pacing QA needs a real, muted audio device")
            for sample in samples:
                e=sample["execution_state"]
                assert e["interpreter_instructions"]==e["unique_native_misses"]==0,e
                if args.dsp=="aot":assert e["dsp_native_instructions"]>0 and e["dsp_interpreter_instructions"]==e["dsp_native_misses"]==0,e
            metrics={"seconds":elapsed,"vi_hz":(last["present_state"]["vi_fields"]-first["present_state"]["vi_fields"])/elapsed,
                "xfb_hz":(last["xfb_pub_count"]["generation"]-first["xfb_pub_count"]["generation"])/elapsed,
                "cpu_ms_per_field":(last["execution_state"]["host_thread_cpu_ns"]-first["execution_state"]["host_thread_cpu_ns"])/1e6/
                    (last["present_state"]["vi_fields"]-first["present_state"]["vi_fields"]),
                **{key:audio_last[key]-audio_first[key] for key in ("underruns","dropped_frames","wait_milliseconds")}}
            measurements[label]={"metrics":metrics,"samples":samples}
            write_json(session/"delivery.json",measurements)
            print(f"{label}: {metrics}",flush=True)
            request(args.port,"screenshot",path=str(session/(label+".ppm")))
            with Image.open(session/(label+".ppm")) as im:im.save(session/(label+".png"))
        wait_field(900);measure("root")
        field=request(args.port,"input_schedule_state")["field"]+30
        for delta,x,y,buttons in ((0,128,28,0),(10,128,128,0),(150,128,128,0x100),(160,128,128,0)):
            request(args.port,"input_schedule",field=field+delta,stick_x=x,stick_y=y,buttons=buttons)
        wait_field(field+360);measure("card")
        request(args.port,"quit")

    run_args=argparse.Namespace(profile="machine-native",coverage=False,lle=args.lle,dsp=args.dsp,
        bios=args.bios.resolve(),disc=None,playtest=False,paced=True,gpu=True,session=args.session,port=args.port,duration=0)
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
        item["qualification"]="passed exercised interval" if 59.5<=metrics["vi_hz"]<=60.5 and 59.5<=metrics["xfb_hz"]<=60.5 and not any(
            metrics[k] for k in ("underruns","dropped_frames","gaps_over_25ms")) else "failed"
    write_json(data/"delivery.json",measurements)
    print({label:item["qualification"] for label,item in measurements.items()},flush=True)


if __name__=="__main__":main()
