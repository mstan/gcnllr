# SPDX-License-Identifier: MIT
"""Read a verified multiboot program from the original player disc."""
import hashlib, struct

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


def read_client(image, header, total, spec):
    """Extract only the declared GBA multiboot client from the verified disc."""
    from rel_format import archive_files
    if type(spec.get("ports")) is not int or not 1 <= spec["ports"] <= 4:
        raise ValueError("Expected one to four handheld ports")
    if 'accessory_port' in spec and (type(spec['accessory_port']) is not int or
                                     not 2 <= spec['accessory_port'] == spec['ports']):
        raise ValueError("Expected one optional handheld after the controller ports")
    direct = 'file' in spec
    path = spec['file' if direct else 'archive'].encode("ascii")
    start, size = struct.unpack_from(">II", header, 0x424)
    if not (12 <= size <= 1 << 20 and 0x440 <= start <= total-size):
        raise ValueError("Invalid GameCube file table")
    image.seek(start)
    table = image.read(size)
    count = struct.unpack_from(">I", table, 8)[0]
    if len(table) != size or not 1 <= count <= size // 12:
        raise ValueError("Incomplete GameCube file table")
    strings = table[12*count:]
    parents = []
    archive = None
    for index in range(1, count):
        while parents and parents[-1][1] == index:
            parents.pop()
        flags, offset, length = struct.unpack_from(">III", table, index*12)
        pos = flags & 0xffffff
        end = strings.find(b"\0", pos)
        if end <= pos:
            raise ValueError("Invalid GameCube filename")
        name = strings[pos:end]
        if flags >> 24:
            if not index < length <= (parents[-1][1] if parents else count):
                raise ValueError("Invalid GameCube directory extent")
            parents.append((name, length))
        elif b"/".join([p[0] for p in parents]+[name]) == path:
            if archive is not None or not (0 < length <= 32 << 20 and 0x440 <= offset <= total-length):
                raise ValueError("Ambiguous or invalid handheld file")
            image.seek(offset)
            archive = image.read(length)
    if archive is None:
        raise ValueError("Missing handheld file")
    if direct:
        # Some clients carry a reserved final word excluded by the console's JoyBoot call.
        client = archive[:-4] if spec.get("reserved_word") else archive
    else:
        client = dict(archive_files(archive)).get(spec["member"])
    if not client or len(client) > 256*1024 or hashlib.sha256(client).hexdigest() != spec["sha256"]:
        raise ValueError("Unexpected handheld program")
    return client


def program_image(data, spec):
    base = 0x02000000
    image = bytearray(data)
    if 'expand' in spec:
        stream = spec['expand']
        destination = int(stream['address'], 0) - base
        # The loader can relocate trailing data before expanding over it.
        # Only the executable view is used for code generation and binding.
        if not stream['offset'] < destination < 0x40000:
            raise ValueError("Invalid EWRAM destination")
        body = lz77(data, stream['offset'], 0x40000 - destination)
        if hashlib.sha256(body).hexdigest() != stream['sha256']:
            raise ValueError("Unexpected decompressed handheld program")
        if destination > len(image):
            image.extend(bytes(destination - len(image)))
        image[destination:destination + len(body)] = body
    return image
