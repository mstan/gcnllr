# SPDX-License-Identifier: MIT
"""Read a verified multiboot program from the original player disc."""
import hashlib, os, struct, zipfile
from pathlib import Path


def reader_image(path, spec):
    """Read one retail cartridge in memory. No archive names become paths."""
    if not path:
        raise ValueError("Choose the U.S. e-Reader ROM or set Port 2 to None.")
    source = Path(path)
    size = 8 << 20
    if not source.is_file() or source.stat().st_size > 16 << 20:
        raise ValueError("Missing or oversized e-Reader file. Choose the original U.S. cartridge.")
    if source.suffix.lower() == '.zip':
        with zipfile.ZipFile(source) as archive:
            members = [m for m in archive.infolist() if m.filename.lower().endswith('.gba')]
            if len(members) != 1 or members[0].file_size != size:
                raise ValueError("Choose a ZIP with exactly one U.S. e-Reader .gba file.")
            with archive.open(members[0]) as file:
                data = file.read(size + 1)
    elif source.suffix.lower() == '.gba':
        with source.open('rb') as file:
            data = file.read(size + 1)
    else:
        raise ValueError("Choose a .gba file or a ZIP containing one .gba file.")
    if len(data) == size and data[0xac:0xaf] == b'PSA' and data[0xaf:0xb0] != b'E':
        raise ValueError("Wrong region. Choose the U.S. e-Reader cartridge.")
    if (len(data) != size or data[0xac:0xb2] != b'PSAE01' or
            hashlib.sha256(data).hexdigest() != spec['sha256']):
        raise ValueError("This cartridge does not match the supported U.S. e-Reader.")
    return data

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
    if 'cartridge' in spec:
        if spec['cartridge'] != 'e-reader' or 'accessory_port' not in spec:
            raise ValueError("Unsupported linked cartridge")
        return reader_image(os.environ.get('GCNLLR_GBA_ROM'), spec)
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


def vpk0(blob):
    """Expand a mode-zero e-Reader download into its EWRAM code view."""
    size = int.from_bytes(blob[4:8], 'big')
    if blob[:4] != b'vpk0' or not 0 < size <= 0x40000 or blob[8:9] != b'\0':
        raise ValueError("Invalid reader download header")
    cursor = 72

    def bits(count):
        nonlocal cursor
        if count > 32 or cursor + count > 8*len(blob):
            raise ValueError("Invalid reader download bitstream")
        result = 0
        for _ in range(count):
            result = result*2 + ((blob[cursor//8] >> (7 - cursor%8)) & 1)
            cursor += 1
        return result

    def tree():
        stack = []
        for _ in range(256):
            if bits(1) == 0:
                stack.append(bits(8))
            elif len(stack) == 1:
                return stack[0]
            elif len(stack) >= 2:
                stack[-2:] = [tuple(stack[-2:])]
            else:
                break
        raise ValueError("Invalid reader download tree")

    def value(node):
        while isinstance(node, tuple):
            node = node[bits(1)]
        return bits(node)

    offsets, lengths = tree(), tree()
    out = bytearray()
    while len(out) < size:
        if not bits(1):
            out.append(bits(8))
            continue
        distance, length = value(offsets), value(lengths)
        if not 0 < distance <= len(out) or not 0 < length <= size-len(out):
            raise ValueError("Invalid reader download back reference")
        for _ in range(length):
            out.append(out[-distance])
    return out

def program_image(data, spec, disc=None, header=None, total=None):
    base = 0x02000000
    image = bytearray(data)
    if 'reader_download' in spec:
        # The cartridge still receives the actual program over the cable.
        # Append only a reference for compiling and guarding RAM instructions.
        module = spec['reader_download']
        source = read_client(disc, header, total, dict(module, ports=1))
        prefix = 2 if len(source) <= 65537 else 4
        if int.from_bytes(source[:prefix], 'little') != len(source)-prefix:
            raise ValueError("Invalid reader download size")
        code = vpk0(source[prefix:])
        end = int(module['code_size'], 0)
        if spec.get('cartridge') != 'e-reader' or not 0 < end <= len(code):
            raise ValueError("Invalid reader download code range")
        image.extend(code[:end])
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


def card_image(path):
    """Select one physical card. Pair labelled strips without extracting paths."""
    import re
    file = Path(path)
    if not file.is_file():
        raise ValueError("Card file missing. Choose another card or remove it.")
    def numbered(name):
        return re.fullmatch(r'(.+) \(Strip ([12])\)\.raw', name, re.I)
    def read_strip(f):
        data = f.read(2913)
        if len(data) not in (1872, 2912) or len(set(data)) < 3:
            raise ValueError("Incomplete dot code. Choose a raw e-Reader strip.")
        return data
    if file.suffix.lower() == '.zip':
        if file.stat().st_size > 1 << 20:
            raise ValueError("Choose one card ZIP, not the entire collection.")
        with zipfile.ZipFile(file) as z:
            members = [m for m in z.infolist() if m.filename.lower().endswith('.raw')]
            if len(members) == 2:
                members.sort(key=lambda m: m.filename.casefold())
                a, b = [numbered(m.filename) for m in members]
                if not a or not b or a[1] != b[1] or a[2] != '1' or b[2] != '2':
                    raise ValueError("Choose one card with matching Strip 1 and Strip 2 files.")
            elif len(members) != 1 or numbered(members[0].filename):
                raise ValueError("Choose a ZIP containing one complete card.")
            strips = []
            for m in members:
                if m.file_size not in (1872,2912):
                    raise ValueError("The ZIP contains an incomplete strip.")
                with z.open(m) as src:
                    strips.append(read_strip(src))
    elif file.suffix.lower() == '.raw':
        pair = numbered(file.name)
        files = [file]
        if pair:
            files = [file.with_name(file.name[:pair.start(2)] + n + file.name[pair.end(2):]) for n in '12']
        strips = []
        for member in files:
            if not member.is_file():
                raise ValueError("Keep Strip 1 and Strip 2 together or choose the card ZIP.")
            with member.open('rb') as src:
                strips.append(read_strip(src))
    else:
        raise ValueError("Choose a raw strip or a single card ZIP.")
    if len(strips)==2 and (strips[0] == strips[1] or len(strips[0]) != len(strips[1])):
        raise ValueError("Both different strips of one card are required.")
    return b''.join(strips)


if __name__ == '__main__':
    # Same bounded decoder for launcher file choices and in-session changes.
    import sys
    try:
        if sys.argv[1] == 'rom':
            reader_image(sys.argv[2], {'sha256': sys.argv[3]})
        elif sys.argv[1] == 'card':
            sys.stdout.buffer.write(card_image(sys.argv[2]))
        else:
            raise ValueError("Unknown file type.")
    except (ValueError, OSError, RuntimeError, EOFError, zipfile.BadZipFile) as error:
        msg = str(error) if type(error) is ValueError else "Cannot read this file. Choose an unmodified, unencrypted file."
        sys.stdout.buffer.write(msg.encode('utf-8')[:240])
        raise SystemExit(1)
