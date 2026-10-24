# SPDX-License-Identifier: MIT
"""Compare actual BIOS route artifacts; visual differences require review."""
from __future__ import annotations
import argparse
import hashlib
import json
from pathlib import Path
import wave
from PIL import Image,ImageChops,ImageStat
from common import write_json
from cpu_coverage import summarize_journal
from dsp_coverage import summarize_journal as summarize_dsp


def compare(baseline: Path,candidate: Path) -> dict:
    observations=[json.loads((p/"route-observations.json").read_text()) for p in (baseline,candidate)]
    if observations[0].keys()!=observations[1].keys():raise ValueError("Route checkpoints differ")
    frames={}
    for label in observations[0]:
        a,b=[o[label] for o in observations]
        if a["input_schedule_state"]!=b["input_schedule_state"]:raise ValueError(f"Different guest input at {label}")
        if a["present_state"]["vi_fields"]!=b["present_state"]["vi_fields"]:raise ValueError("Different guest checkpoint")
        for state in (a,b):
            e=state["execution_state"]
            if e["interpreter_instructions"] or e["unique_native_misses"]:raise ValueError("CPU fallback during comparison")
        with Image.open(baseline/(label+".png")) as left,Image.open(candidate/(label+".png")) as right:
            if left.size!=right.size:raise ValueError("Different framebuffer geometry")
            difference=ImageChops.difference(left.convert("RGB"),right.convert("RGB"))
            pixels=difference.tobytes()
            frames[label]={"exact":difference.getbbox() is None,"mean_absolute_channel_error":sum(ImageStat.Stat(difference).mean)/3,
                           "pixels_over_8_percent":100*sum(max(pixels[i:i+3])>8 for i in range(0,len(pixels),3))/(left.width*left.height),
                           "size":list(left.size)}
    pcm=[];formats=[]
    for path in (baseline,candidate):
        with wave.open(str(path/"audio.wav")) as wav:
            formats.append([wav.getnchannels(),wav.getsampwidth(),wav.getframerate(),wav.getnframes()])
            pcm.append(wav.readframes(wav.getnframes()))
    result={"baseline":str(baseline),"candidate":str(candidate),"frames":frames,
            "pcm":{"formats":formats,"exact":formats[0]==formats[1] and pcm[0]==pcm[1],
                   "sha256":[hashlib.sha256(p).hexdigest() for p in pcm]},
            "cpu":[summarize_journal(p/"native-misses.jsonl") for p in (baseline,candidate)],
            "dsp":[summarize_dsp(p/"dsp-aot.jsonl") if (p/"dsp-aot.jsonl").exists() else {"backend":"lle"} for p in (baseline,candidate)]}
    result["qualification"]="exact exercised frame/PCM match" if all(f["exact"] for f in frames.values()) and result["pcm"]["exact"] else "differences require review; not an equivalence pass"
    return result


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline",type=Path);parser.add_argument("candidate",type=Path)
    parser.add_argument("--out",type=Path,required=True)
    args=parser.parse_args();result=compare(args.baseline,args.candidate)
    write_json(args.out,result);print(result["qualification"],flush=True)


if __name__=="__main__":main()
