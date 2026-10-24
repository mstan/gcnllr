# SPDX-License-Identifier: MIT
"""Real-reset BIOS routes with guest-field input and actual provider identities."""
from __future__ import annotations
import argparse
import itertools
import json
from pathlib import Path
import time
from PIL import Image
from common import work_root, write_json
from gcnllr import launch, request
from reference_build import ReferenceBuild
from service_selection import GROUPS, add_service_options, selection

# Full controller states, scheduled against real VI edges, never success flags.
INPUTS = [(940,28,128,0),(950,128,128,0),(1080,128,128,0x100),(1090,128,128,0),
          (1280,128,128,0x100),(1290,128,128,0),
          (1490,128,128,0x200),(1500,128,128,0),
          (1640,128,128,0x200),(1650,128,128,0),
          (1790,128,128,0x200),(1800,128,128,0),
          (1940,228,128,0),(1950,128,128,0),(2080,128,128,0x100),(2090,128,128,0),
          (2280,128,128,0x200),(2290,128,128,0),
          (2430,128,128,0x200),(2440,128,128,0),
          (2580,128,28,0),(2590,128,128,0),(2720,128,128,0x100),(2730,128,128,0)]
CAPTURES = [(900,"root"),(1240,"options"),(1450,"sound"),(2240,"calendar"),(2880,"card")]


def run_route(work: Path, bios: Path, lle: list[str], name: str, port: int, timeout: float, dsp="lle",coverage=False):
    expected = selection(True, lle)
    data = work / "sessions" / name
    if data.exists():
        raise FileExistsError(f"Use a fresh session prefix: {data}")
    observations = {}

    def coordinate(process, session):
        deadline = time.monotonic()+60
        while True:
            if process.poll() is not None:
                raise RuntimeError(f"BIOS exited before debug connection: {session/'run.log'}")
            try:
                state = request(port,"execution_state")
                break
            except OSError:
                if time.monotonic()>deadline: raise
                time.sleep(.05)
        if state.get("services") != expected:
            raise AssertionError(f"Compiled provider identity differs: {state}")
        for field,x,y,buttons in INPUTS:
            request(port,"input_schedule",field=field,stick_x=x,stick_y=y,buttons=buttons)
        for field,label in CAPTURES:
            request(port,"checkpoint_field",field=field)
            deadline = time.monotonic()+timeout
            while not request(port,"checkpoint_status")["parked"]:
                if process.poll() is not None or time.monotonic()>deadline:
                    raise TimeoutError(f"BIOS did not reach field {field}: {session}")
                time.sleep(.05)
            state = {key: request(port,key) for key in
                     ("execution_state","present_state","xfb_pub_count","dsp_state","rtc_state","input_schedule_state")}
            execution = state["execution_state"]
            assert execution["services"] == expected, execution
            assert execution["interpreter_instructions"] == execution["unique_native_misses"] == 0, execution
            if dsp=="aot":
                assert execution["dsp_backend"]=="aot" and execution["dsp_native_instructions"]>0, execution
                assert execution["dsp_interpreter_instructions"]==execution["dsp_native_misses"]==0, execution
            assert state["present_state"]["vi_fields"] == field, state
            assert state["input_schedule_state"]["field"] == field, state
            previous=list(observations.values())[-1] if observations else None
            assert execution["cpu_cycles"]>(previous["execution_state"]["cpu_cycles"] if previous else 0),state
            assert state["xfb_pub_count"]["generation"]>(previous["xfb_pub_count"]["generation"] if previous else 0),state
            assert state["input_schedule_state"]["applied"]==sum(f<=field for f,_,_,_ in INPUTS),state
            request(port,"screenshot",path=str(session/(label+".ppm")))
            with Image.open(session/(label+".ppm")) as img: img.save(session/(label+".png"))
            observations[label] = state
            write_json(session/"route-observations.json",observations)
            print(f"{name}: {label} field={field}; CPU interpreter/misses=0/0",flush=True)
        request(port,"quit")

    args = argparse.Namespace(profile="machine-native",coverage=coverage,lle=lle,bios=bios,disc=None,
        playtest=False,paced=False,gpu=True,session=name,port=port,duration=0,dsp=dsp)
    launch(args,work,coordinate=coordinate)
    write_json(data/"route.json",{"qualification":"execution/coverage evidence; compare actual frames separately",
        "services":expected,"inputs":[dict(field=f,stick_x=x,stick_y=y,buttons=b) for f,x,y,b in INPUTS],
        "captures":dict(CAPTURES),"settings_changed":False,"card_formatted":False,
        "simulation_pacing":"unpaced; debug checkpoints perturb host timing"})
    return data


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work-root",required=True)
    parser.add_argument("--bios",type=Path,required=True)
    parser.add_argument("--session",required=True)
    parser.add_argument("--port",type=int,default=45450)
    parser.add_argument("--jobs",type=int,default=2)
    parser.add_argument("--timeout",type=float,default=240)
    parser.add_argument("--matrix",action="store_true",help="Build and run all eight provider compositions serially")
    parser.add_argument("--no-build",action="store_true")
    add_service_options(parser)
    args = parser.parse_args()
    if Path(args.session).name!=args.session or args.session in (".",".."):
        parser.error("--session must be a simple directory name")
    if args.matrix and args.lle:parser.error("Use --matrix or --lle")
    work = work_root(args.work_root)
    if args.dsp=="aot" and not args.dsp_aot_dir and not args.no_build:
        from prepare_dsp import prepare
        args.dsp_aot_dir=prepare(work,args.bios.resolve(),jobs=args.jobs)
    generated = Path(json.loads((work/"reference/ipl.json").read_text())["generated"])
    choices = [[g for g,flag in zip(GROUPS,flags) if flag]
               for flags in itertools.product((False,True),repeat=3)] if args.matrix else [args.lle]
    for index,lle in enumerate(choices):
        name = args.session+"-"+"-".join("l" if g in lle else "h" for g in GROUPS)
        if not args.no_build:
            build = ReferenceBuild(work,args.jobs,coverage=False,lle=lle,
                native_gx=work/"native/app/gcnllr-services/gcnllr-native-gx.dll",dsp=args.dsp,dsp_aot_dir=args.dsp_aot_dir)
            build.configure(generated)
            build.compile("gcn_boot")
        run_route(work,args.bios.resolve(),lle,name,args.port+index,args.timeout,args.dsp)


if __name__ == "__main__": main()
