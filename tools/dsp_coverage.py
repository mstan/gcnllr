# SPDX-License-Identifier: MIT
"""Validate durable DSP native-execution evidence, including failed runs."""
from __future__ import annotations
import json
from pathlib import Path


def summarize_journal(path: Path) -> dict:
    begin=False;last=False;summary=None;malformed=0;misses=set();bindings=0
    if path.is_file():
        for line in path.read_text().splitlines():
            last=False
            try:
                event=json.loads(line)
                kind=event["event"]
                if kind=="capture_begin":
                    if begin or event["backend"]!="aot" or type(event["strict"]) is not bool:
                        raise ValueError("Invalid/duplicate DSP capture")
                    begin=True
                elif not begin:raise ValueError("DSP capture has no beginning")
                elif kind=="code_binding":
                    if event["base"] not in (0,0x8000) or type(event["compiled"]) is not bool:
                        raise ValueError("Invalid DSP binding")
                    if len(event["hash"])!=16:raise ValueError("Invalid DSP identity")
                    int(event["hash"],16);bindings+=1
                elif kind=="native_miss":
                    for name in ("pc","raw"):
                        if type(event[name]) is not int or not 0<=event[name]<=65535:
                            raise ValueError("Invalid DSP miss")
                    if len(event["image_hash"])!=16:raise ValueError("Invalid DSP identity")
                    int(event["image_hash"],16);misses.add((event["image_hash"],event["pc"]))
                elif kind=="summary":
                    if summary is not None:raise ValueError("Duplicate DSP summary")
                    for name in ("native_instructions","interpreter_instructions","unique_misses","bindings"):
                        if type(event[name]) is not int or event[name]<0:raise ValueError("Invalid DSP count")
                    if type(event["failed"]) is not bool:raise ValueError("Invalid DSP failure flag")
                    summary=event;last=True
                else:raise ValueError("Unknown DSP event")
            except (ValueError,KeyError,TypeError):malformed+=1
    complete=bool(begin and last and summary is not None and not malformed and
                  summary["unique_misses"]==len(misses) and summary["bindings"]==bindings)
    result={"journal_complete":complete,"malformed_lines":malformed}
    for key in ("native_instructions","interpreter_instructions","unique_misses","bindings","failed"):
        result[key]=summary[key] if summary else None
    result["zero_fallback"]=(summary["native_instructions"]>0 and summary["interpreter_instructions"]==0 and
                             summary["unique_misses"]==0 and not summary["failed"]) if complete else None
    return result
