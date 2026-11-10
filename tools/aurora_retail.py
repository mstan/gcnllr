# SPDX-License-Identifier: MIT
"""Compatibility entry for the single shared native GX adapter."""
from pathlib import Path
import runpy
import sys

SOURCE=Path(__file__).resolve().parents[1]/"third_party/lle/runtime/native/gx/aurora_retail.py"
_shared=runpy.run_path(str(SOURCE))
once=_shared["once"]
compose_texture=_shared["compose_texture"]
def compose(text,root):
    return _shared["compose"](text,SOURCE.parent)

if __name__=="__main__":
    if "--root" in sys.argv:sys.argv[sys.argv.index("--root")+1]=str(SOURCE.parent)
    runpy.run_path(str(SOURCE),run_name="__main__")
