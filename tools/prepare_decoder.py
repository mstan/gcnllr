# SPDX-License-Identifier: MIT
"""Developer-only staging of the pinned decoder, once per work directory."""
from functools import lru_cache
from pathlib import Path
import subprocess
import sys


@lru_cache(maxsize=None)
def prepare_decoder(work: Path):
    decoder = Path(__file__).resolve().parents[1] / 'external/shared-cores/recomp-compression-core'
    bindings = work / 'compression'
    subprocess.run([sys.executable, '-B', str(decoder / 'tools/build_decoder.py'),
                    '--target-dir', str(work / 'cache/compression'),
                    '--python-dir', str(bindings)], check=True)
    sys.path.insert(0, str(bindings))
