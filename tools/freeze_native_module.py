# SPDX-License-Identifier: MIT
"""Retain a verified built CPU module without relabeling its code producers.

The private DLL, receipts and framework inputs form a comparison snapshot.
Game bodies remain in their prepared private tree. Execution qualification is
unchanged by freezing a build.
"""
from __future__ import annotations
import argparse
import json
from pathlib import Path
import shutil
from common import ROOT, digest, write_json
from native_rels import verify_prepared, current_rebuild_inputs, dol_identity


def freeze(receipt: Path, destination: Path, composite: Path, work: Path) -> Path:
    receipt = receipt.resolve()
    destination = destination.resolve()
    composite = composite.resolve()
    work = work.resolve()
    if destination.exists():
        raise FileExistsError('Use a new CPU comparison directory')
    identity = digest(receipt)
    record = json.loads(receipt.read_text(encoding='utf-8'))
    module = Path(record['module']).resolve()
    prepared = json.loads((receipt.parent / 'native-rels.json').read_text(encoding='utf-8'))
    if record['rel_adaptation'] != prepared:
        raise ValueError('Built CPU receipt differs from its prepared adaptation')
    if not record['current_rebuild_inputs']['verified_after_build']:
        raise ValueError('CPU input inventory was not checked after compilation')
    inventory = Path(record['current_rebuild_inputs']['path'])
    if digest(inventory) != record['current_rebuild_inputs']['sha256']:
        raise ValueError('Built CPU inventory changed')
    observed = json.loads(inventory.read_text(encoding='utf-8'))
    verify_prepared(composite, receipt.parent, work, prepared)
    if current_rebuild_inputs(composite, receipt.parent, work, prepared) != observed:
        raise ValueError('Current CPU inputs differ from the completed build')
    inputs = [(module, Path(module.name), record['sha256']),
              (receipt, Path('provenance/built.json'), identity),
              (inventory, Path('provenance/current-rebuild-inputs.json'), digest(inventory)),
              (receipt.parent / 'native-rels.json', Path('provenance/native-rels.json'),
               digest(receipt.parent / 'native-rels.json'))]
    anchors = {'dol_adaptation': dol_identity(prepared, receipt.parent, work)}
    anchors.update(prepared.get('memory_refresh', {}))
    for name, row in anchors.items():
        if isinstance(row, dict) and set(('path', 'sha256')) <= row.keys():
            source = Path(row['path']).resolve()
            inputs.append((source, Path('provenance') / (name + '-' + source.name), row['sha256']))
    # Preserve the current framework compilation sources and orchestrator,
    # independently of the original generator identities kept in the receipt.
    sources = {Path(name).resolve(): sha for name, sha in observed['files'].items()
               if Path(name).resolve().is_relative_to(ROOT.resolve())}
    from native_rels import __file__ as orchestrator
    sources[Path(orchestrator).resolve()] = digest(Path(orchestrator))
    for source, sha in sources.items():
        inputs.append((source, Path('sources') / source.relative_to(ROOT), sha))
    for source, _, sha in inputs:
        if digest(source) != sha:
            raise ValueError('CPU freeze input changed: ' + str(source))
    destination.mkdir(parents=True)
    for source, relative, sha in inputs:
        target = destination / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, target)
        if digest(target) != sha or digest(source) != sha:
            raise RuntimeError('CPU input changed while freezing: ' + str(source))
    verify_prepared(composite, receipt.parent, work, prepared)
    if digest(receipt) != identity or current_rebuild_inputs(
            composite, receipt.parent, work, prepared) != observed:
        raise RuntimeError('CPU build inputs changed while freezing')
    record['module'] = str(destination / module.name)
    record['snapshot'] = dict(source_receipt=str(receipt), source_receipt_sha256=identity,
                            tool_sha256=digest(Path(__file__)),
                            current_framework_sources={str(p.relative_to(ROOT)): sha
                                                       for p, sha in sources.items()},
                            qualification='Verified built comparison; actual route and performance remain separate')
    # The original path/hash remains recorded in provenance/built.json.
    record['current_rebuild_inputs']['path'] = str(destination / 'provenance/current-rebuild-inputs.json')
    output = destination / 'built.json'
    write_json(output, record)
    return output


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--receipt', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--composite', type=Path, required=True)
    parser.add_argument('--work-root', type=Path, required=True)
    args = parser.parse_args()
    print(freeze(args.receipt, args.out, args.composite, args.work_root), flush=True)


if __name__ == '__main__':
    main()
