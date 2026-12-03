# SPDX-License-Identifier: MIT
"""Compile real firmware into RecompCore's native CPU ABI; never seed guest RAM."""
from __future__ import annotations
import argparse
import hashlib
import json
from pathlib import Path
import struct
import zlib
from common import digest, environment, run, work_root, write_json
from native_system import resolve_system_calls


def dol_image(sections: list[tuple[int, bytes]], entry: int) -> bytes:
    """A private compiler input container, not a runtime boot executable."""
    if not 1 <= len(sections) <= 7:
        raise ValueError('Firmware compiler input needs one to seven text ranges')
    header = bytearray(0x100)
    payload = bytearray()
    ranges = []
    for index, (address, data) in enumerate(sections):
        if address & 3 or len(data) & 3 or not data or address + len(data) > 0x100000000:
            raise ValueError('Invalid firmware text range')
        if any(address < end and start < address + len(data) for start, end in ranges):
            raise ValueError('Overlapping firmware text ranges')
        ranges.append((address, address + len(data)))
        struct.pack_into('>I', header, 4 * index, 0x100 + len(payload))
        struct.pack_into('>I', header, 0x48 + 4 * index, address)
        struct.pack_into('>I', header, 0x90 + 4 * index, len(data))
        payload.extend(data)
    if entry & 3 or not any(start <= entry < end for start, end in ranges):
        raise ValueError('Entry is outside firmware text')
    struct.pack_into('>I', header, 0xE0, entry)
    return bytes(header + payload)


def prepare(work: Path, ipl: Path, compiler: Path, descrambler: Path, *,
            post_dma: Path | None = None, vectors: Path | None = None,
            bootstrap_receipt: Path | None = None, jobs: int = 2) -> Path:
    if ipl.stat().st_size != 0x200000:
        raise ValueError('Expected a 2 MiB original IPL image')
    if bool(post_dma) != bool(vectors):
        raise ValueError('Complete firmware needs both actual post-DMA and vector captures')
    if post_dma and not bootstrap_receipt:
        raise ValueError('Captured native coverage requires its real-boot provenance receipt')
    identity = {'ipl': digest(ipl), 'compiler': digest(compiler),
                'descrambler': digest(descrambler), 'cpu_abi': 6,
                'post_dma': digest(post_dma) if post_dma else None,
                'vectors': digest(vectors) if vectors else None, 'generator': digest(Path(__file__))}
    identity['system_codegen'] = digest(Path(__file__).with_name('native_system.py'))
    identity['bootstrap_receipt'] = digest(bootstrap_receipt) if bootstrap_receipt else None
    identity['rom_sections']=not bool(post_dma)
    stage = 'complete' if post_dma else 'rom-sections'
    key = hashlib.sha256(json.dumps(identity, sort_keys=True).encode()).hexdigest()[:12]
    base = work / 'recompcore-system' / ('firmware-' + identity['ipl'][:12]) / (stage + '-' + key)
    stamp = base / 'firmware-native.json'
    if stamp.is_file():
        previous = json.loads(stamp.read_text(encoding='utf-8'))
        if previous.get('identity') == identity and previous.get('outputs') and all(
                (base / name).is_file() and digest(base / name) == value
                for name, value in previous['outputs'].items()):
            print('Reusing verified RecompCore firmware source', flush=True)
            return base / 'native/generated'
        raise RuntimeError('Existing firmware generation differs; use a fresh work root or audit it first')
    base.mkdir(parents=True, exist_ok=True)
    env = environment(work)
    descr = base / 'descrambled.bin'
    run([descrambler, ipl, '-o', descr], env=env, log=base / 'descramble.log')
    data = descr.read_bytes()
    sections = [(0xFFF00100, data[0x100:0x800])]
    if not post_dma:
        # The reset loader copies this exact original ROM range into MEM1.
        # Compile its functions without supplying startup RAM or installed
        # vectors. Actual reset/EXI/DMA still populate all runtime bytes.
        sections.append((0x81300000,data[0x820:0x820+0x16FFE0]))
    if post_dma:
        proof = json.loads(bootstrap_receipt.read_text(encoding='utf-8'))
        captured_root = Path(proof['generated']).resolve().parents[1]
        if (proof.get('identity', {}).get('firmware', {}).get('ipl.bin') != identity['ipl'] or
            proof.get('real_bs1_dma') != 'passed' or proof.get('installed_syscall_vector') != 'passed' or
            post_dma.resolve().parent != captured_root or vectors.resolve().parent != captured_root):
            raise ValueError('Capture provenance does not identify this firmware and real reset route')
        code = post_dma.read_bytes()
        low = vectors.read_bytes()
        if len(code) != 0x270000 or len(low) != 0x3000:
            raise ValueError('Unexpected real boot capture extents')
        # This capture follows real vector installation, not the instant DMA
        # ends: initialized globals/BSS have legitimately changed by then. The
        # complete original DMA is checked by the native reset execution gate;
        # here check unchanged boot entry code and the source's provenance.
        if code[0x100000:0x100100] != data[0x820:0x920]:
            raise ValueError('Captured stage-two entry does not match this firmware')
        if bytes.fromhex('4c000064') not in low[0xC00:0xD00]:
            raise ValueError('Real boot capture has no installed syscall return')
        sections += [(0x81200000, code), (0x80000000, low)]
    source = base / 'firmware-compiler-input.dol'
    source.write_bytes(dol_image(sections, 0xFFF00100))
    run([compiler, '--gamecube', '--cpu', 'gekko', '--semantics', 'exact',
         '--instrumentation', 'none', '--partition-instructions', '4096',
         '-j' + str(jobs), source, base / 'native'], env=env, log=base / 'generate.log')
    generated = base / 'native/generated'
    (generated / 'firmware_identity.h').write_text(
        '#define GCN_FIRMWARE_IPL_SHA256 "' + identity['ipl'] + '"\n' +
        '#define GCN_FIRMWARE_BS1_CRC32 0x%08Xu\n' % zlib.crc32(data[0x100:0x800]),
        encoding='utf-8')
    files = sorted(generated.glob('*.h')) + sorted(generated.glob('*.c'))
    files += sorted((generated / 'chunks').glob('*.c'))
    if not (generated / 'generated.h').is_file() or not files:
        raise RuntimeError('Firmware compiler produced no native module')
    native_system_counts: dict[str, int] = {}
    for path in files:
        if path.suffix != '.c': continue
        original = path.read_text(encoding='utf-8')
        rewritten, counts = resolve_system_calls(original)
        if rewritten != original: path.write_text(rewritten, encoding='utf-8', newline='\n')
        for name, count in counts.items(): native_system_counts[name] = native_system_counts.get(name, 0) + count
    write_json(stamp, {'identity': identity, 'stage': stage,
        'outputs': {str(path.relative_to(base)).replace('\\', '/'): digest(path) for path in files},
        'runtime_initialization': 'none; compiled functions only',
        'native_system_calls': native_system_counts,
        'native_execution': 'unverified'})
    write_json(work / 'recompcore-system/firmware.json', {
        'identity': identity, 'stage': stage, 'generated': str(generated), 'receipt': str(stamp)})
    return generated


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--work-root', required=True)
    parser.add_argument('--ipl', required=True, type=Path)
    parser.add_argument('--compiler', required=True, type=Path)
    parser.add_argument('--descrambler', required=True, type=Path)
    parser.add_argument('--post-dma', type=Path)
    parser.add_argument('--vectors', type=Path)
    parser.add_argument('--bootstrap-receipt', type=Path)
    parser.add_argument('--jobs', type=int, default=2)
    args = parser.parse_args()
    if args.jobs < 1: parser.error('jobs must be positive')
    print(prepare(work_root(args.work_root), args.ipl.resolve(), args.compiler.resolve(),
                  args.descrambler.resolve(), post_dma=args.post_dma, vectors=args.vectors,
                  bootstrap_receipt=args.bootstrap_receipt, jobs=args.jobs))


if __name__ == '__main__':
    main()
