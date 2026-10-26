# SPDX-License-Identifier: MIT
"""Verify the actual private inputs of a native title build."""
from __future__ import annotations
import json
from pathlib import Path
from common import digest


def add_native_options(parser):
    parser.add_argument('--native-title',type=Path,
        help='Prepared private native title module; live code identities remain mandatory')
    parser.add_argument('--native-title-clang',type=Path,
        help='Optional Clang executable for that module on the MinGW64 machine ABI')


def native_identity(directory: Path) -> dict:
    root=directory.resolve()
    manifest=json.loads((root/'identity.json').read_text(encoding='utf-8'))
    outputs=manifest.get('outputs')
    if not isinstance(outputs,dict) or not outputs:
        raise ValueError('Native title identity must name its actual source outputs')
    for name,expected in outputs.items():
        if not isinstance(name,str) or not isinstance(expected,str):
            raise ValueError('Invalid native title output identity')
        relative=Path(name)
        if relative.is_absolute() or '..' in relative.parts:
            raise ValueError('Native title output must stay inside its module')
        path=(root/relative).resolve()
        try:path.relative_to(root)
        except ValueError as exc:
            raise ValueError('Native title output resolves outside its module') from exc
        if not path.is_file() or digest(path)!=expected:
            raise ValueError('Native title source differs from its identity: '+name)
    return manifest
