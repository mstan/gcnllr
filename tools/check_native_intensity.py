# SPDX-License-Identifier: MIT
"""Actual same-FIFO raw/I8 copies against an independent integer byte oracle.

Hidden, muted and ROM-free. Uniform EFB clears and an identity copy filter
isolate conversion from geometry, TEV and vertical filtering. This does not
qualify arbitrary filters, GPU-owned texture sampling or a game's rendering.
"""
from __future__ import annotations
import argparse
import ctypes as c
import json
import os
from pathlib import Path
import struct
from check_native_services import GX_ABI,Api, Config, Status, BP, WRITE, EPOCH, OWN, ACCESS
from common import digest, environment, write_json


def run(library: Path, out: Path):
    out.mkdir(parents=True, exist_ok=False)
    os.environ.update(environment(out / 'environment'))
    os.environ.update(SDL_AUDIO_DRIVER='dummy', SDL_VIDEO_WINDOW_ACTIVATE_WHEN_SHOWN='0',
                      GCNLLR_GPU_VALIDATE='1')
    directory = os.add_dll_directory(str(library.parent)) if os.name == 'nt' else None
    dll = c.CDLL(str(library))
    dll.gcnllr_native_gx_get_api.argtypes = [c.c_uint32]
    dll.gcnllr_native_gx_get_api.restype = c.POINTER(Api)
    pointer = dll.gcnllr_native_gx_get_api(GX_ABI)
    if not pointer:
        raise ValueError('Expected native GX ABI8 provider')
    api = pointer.contents
    mem = (c.c_uint8 * (24 * 1024 * 1024))()
    events, errors, stream = [], [], []

    @BP
    def bp(user, reg, value):
        if reg == 0x45:
            events.append('finish')

    @WRITE
    def write(user, address, data, size, flags, width, height, stride):
        if address > len(mem) or size > len(mem) - address:
            errors.append('Copy outside MEM1')
            return 0
        if flags == 0:
            if width or height or stride:
                errors.append('Texture copy has display geometry')
                return 0
            events.append('texture')
        elif flags != 1:
            errors.append('Unexpected eager copy flags: ' + str(flags))
            return 0
        c.memmove(c.addressof(mem) + address, data, size)
        return 1

    for name in ('data', 'cache'):
        (out / name).mkdir()
    cfg = Config(GX_ABI, b'GameCube intensity copy contract', str(out / 'data').encode(),
                 str(out / 'cache').encode(), 1, mem, len(mem), None, bp, write,
                 EPOCH(), EPOCH(), OWN(), ACCESS(), ACCESS())
    report = dict(library=str(library), sha256=digest(library), cases=[],
                  qualification=__doc__, status='incomplete')
    active = False

    def send(items):
        raw = b''.join(b'\x61' + struct.pack('>I', reg << 24 | value) for reg, value in items)
        raw += bytes((-len(raw)) % 32)
        stream.append(raw)
        data = (c.c_uint8 * len(raw)).from_buffer_copy(raw)
        if not api.fifo(data, len(raw)) or not api.drain():
            raise RuntimeError('Retail FIFO rejected')

    try:
        if not api.start(c.byref(cfg)):
            raise RuntimeError('GX start failed')
        active = True
        send([(0xfe, 0xffffff), (0x40, 0x10), (0x41, 0x18), (0x43, 0),
              (0x4e, 256), (0x4d, 1), (0x51, 0xffffff),
              (0x53, 21 << 12 | 22 << 18), (0x54, 21)])
        colors = [(255, 0, 0), (0, 255, 0), (0, 0, 255), (255, 255, 255),
                  (0, 0, 0), (33, 127, 201), (250, 129, 59)]
        for index, (red, green, blue) in enumerate(colors):
            send([(0x49, 0), (0x4a, 3 << 10 | 7), (0x4b, 0x40000 >> 5),
                  (0x4f, 0xff00 | red), (0x50, green << 8 | blue),
                  (0x52, (1 << 14) | (1 << 11) | 3), (0x45, 2)])
            peek = c.c_uint32()
            if not api.peek(0, 2, 1, c.byref(peek)) or peek.value != (
                    0xff000000 | red << 16 | green << 8 | blue):
                raise AssertionError('Uniform source EFB differs from the requested clear')
            for auto in (0, 1):
                for intensity in (0, 1):
                    address = 0x50000 + (index * 4 + auto * 2 + intensity) * 0x100
                    c.memset(c.addressof(mem) + address, 0xa5, 64)
                    begin = len(events)
                    send([(0x49, 0), (0x4a, 3 << 10 | 7), (0x4b, address >> 5),
                          (0x4d, 1), (0x52, 2 << 3 | intensity << 15 | auto << 16), (0x45, 2)])
                    # One 8x4 I8/R8 tile. Both trigger bits are necessary for
                    # luma conversion; otherwise the selected red byte is raw.
                    value = ((66 * red + 129 * green + 25 * blue + 128) // 256 + 16
                             if auto and intensity else red)
                    expected = bytes([value]) * 32
                    actual = bytes(mem[address:address + 32])
                    padding = bytes(mem[address + 32:address + 64]) == b'\xa5' * 32
                    ordered = events[begin:] == ['texture', 'finish']
                    passed = actual == expected and padding and ordered
                    case = dict(rgb=[red, green, blue], source_argb=f'{peek.value:08x}',
                                auto=auto, intensity=intensity, expected=value,
                                actual_values=sorted(set(actual)), padding=padding,
                                publication_before_pe=ordered, passed=passed)
                    report['cases'].append(case)
                    name = f'{index}-{auto}-{intensity}'
                    (out / (name + '-actual.bin')).write_bytes(actual)
                    (out / (name + '-expected.bin')).write_bytes(expected)
        status = Status()
        api.status(c.byref(status))
        if errors or status.failed or not all(case['passed'] for case in report['cases']):
            raise AssertionError(dict(callback_errors=errors, failed_cases=[
                case for case in report['cases'] if not case['passed']]))
        report['status'] = 'passed'
        return report
    finally:
        if active:
            api.stop()
        if directory:
            directory.close()
        raw = b''.join(stream)
        (out / 'fifo.bin').write_bytes(raw)
        report['fifo_sha256'] = digest(out / 'fifo.bin')
        write_json(out / 'result.json', report)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--library', type=Path, required=True)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    print(json.dumps(run(args.library.resolve(), args.out.resolve()), indent=2))


if __name__ == '__main__':
    main()
