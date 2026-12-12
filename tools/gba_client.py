# SPDX-License-Identifier: MIT
"""Prepare a multiboot program for native ARM generation from the disc client."""
import hashlib

def lz77(blob, offset, limit):
    """Decode a declared BIOS LZ77 WRAM stream, bounding both input and output."""
    if offset < 0 or offset+4 > len(blob) or blob[offset] != 0x10:
        raise ValueError("Expected a GBA LZ77 header")
    size = int.from_bytes(blob[offset+1:offset+4], 'little')
    if not 0 < size <= limit:
        raise ValueError("Expanded handheld code exceeds its memory region")
    out = bytearray()
    source = iter(blob[offset+4:])
    try:
        while len(out) < size:
            flags = next(source)
            for shift in range(7, -1, -1):
                if len(out) == size:
                    break
                if flags & (1 << shift):
                    pair = next(source)*256 + next(source)
                    length, distance = (pair >> 12)+3, (pair & 4095)+1
                    if distance > len(out) or length > size-len(out):
                        raise ValueError("Invalid GBA LZ77 back reference")
                    for _ in range(length):
                        out.append(out[-distance])
                else:
                    out.append(next(source))
    except StopIteration as error:
        raise ValueError("Truncated GBA LZ77 stream") from error
    return out


def prepare_program(client, spec):
    # This address map is compiler input only. The game still transfers the
    # original client and executes its own loader in the running handheld.
    base = 0x02000000
    data = client.read_bytes()
    image = bytearray(data)
    if 'expand' in spec:
        stream = spec['expand']
        destination = int(stream['address'], 0) - base
        if not len(data) <= destination < 0x40000:
            raise ValueError("Expected a separate EWRAM destination")
        body = lz77(data, stream['offset'], 0x40000 - destination)
        if hashlib.sha256(body).hexdigest() != stream['sha256']:
            raise ValueError("Unexpected decompressed handheld program")
        image.extend(bytes(destination - len(image)))
        image.extend(body)
    rows = []
    for address, mode in spec.get('entries', {}).items():
        pc = int(address, 0)
        if (mode not in ('arm', 'thumb') or pc % (4 if mode == 'arm' else 2)
                or not base <= pc < base+len(image)):
            raise ValueError("Invalid multiboot execution entry")
        rows.append(f"0x{pc:08x}\t{mode}\tentry_{pc:08x}\n")
    for name, content in (('program.bin', image), ('entries.tsv', ''.join(rows).encode())):
        path = client.with_name(name)
        if not path.exists() or path.read_bytes() != content:
            path.write_bytes(content)
