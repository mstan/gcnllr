# SPDX-License-Identifier: MIT
"""Freeze a verified native-system executable, runtime closure and source record.

This preserves a comparison artifact; it does not qualify its execution.
Generated firmware/game code and native memory cards are never copied here.
"""
from __future__ import annotations
import argparse
import json
from pathlib import Path
import shutil
from common import ROOT, digest, write_json


def freeze(receipt: Path, destination: Path) -> Path:
    receipt = receipt.resolve()
    destination = destination.resolve()
    identity = digest(receipt)
    record = json.loads(receipt.read_text(encoding='utf-8'))
    executable = Path(record['executable']).resolve()
    if destination.exists():
        raise FileExistsError('A frozen comparison must use a new directory: ' + str(destination))
    inputs = [(executable, Path(executable.name), record['sha256'])]
    libraries = record['runtime_libraries']
    sources = record['machine_sources']
    if not libraries or not sources:
        raise ValueError('Missing runtime closure or machine source identities')
    for name, expected in libraries.items():
        if Path(name).name != name or name in ('.', '..', executable.name):
            raise ValueError('Invalid native runtime basename: ' + name)
        inputs.append((executable.parent / name, Path(name), expected))
    for name, expected in sources.items():
        relative = Path(name)
        if relative.is_absolute() or '..' in relative.parts:
            raise ValueError('Invalid machine source path: ' + name)
        source = (ROOT / relative).resolve()
        source.relative_to(ROOT.resolve())
        inputs.append((source, Path('sources') / relative, expected))
    # Fail before creating output when the build no longer describes its inputs.
    for source, _, expected in inputs:
        if digest(source) != expected:
            raise ValueError('Input differs from the built receipt: ' + str(source))
    destination.mkdir(parents=True)
    for source, relative, expected in inputs:
        target = destination / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, target)
        if digest(target) != expected or digest(source) != expected:
            raise RuntimeError('Input changed while freezing: ' + str(source))
    if digest(receipt) != identity:
        raise RuntimeError('Build receipt changed while freezing')
    # Check the entire set again: an earlier source can change during a later copy.
    for source, _, expected in inputs:
        if digest(source) != expected:
            raise RuntimeError('Input changed while freezing: ' + str(source))
    record['executable'] = str(destination / executable.name)
    record['snapshot'] = {
        'source_receipt': str(receipt), 'source_receipt_sha256': identity,
        'source_directory': str(destination / 'sources'),
        'tool_sha256': digest(Path(__file__)),
        'qualification': 'Hash-verified comparison snapshot; original execution qualification unchanged',
    }
    output = destination / 'native-build.json'
    write_json(output, record)
    return output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--receipt', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    print(freeze(args.receipt, args.out), flush=True)


if __name__ == '__main__':
    main()
