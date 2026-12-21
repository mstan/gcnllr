# SPDX-License-Identifier: MIT
"""Bounded GameCube REL, Yaz0, RARC, U8 and FSYS input readers. No machine state."""
from dataclasses import dataclass
import re
import struct


def module_filename(name, build):
    """Strip only a declared disc namespace, before validating the local basename."""
    prefix = build.get('rel_prefix', '')
    if not isinstance(prefix, str) or (prefix and not re.fullmatch(r'[A-Za-z0-9_]+\.', prefix)):
        raise ValueError('Invalid retail REL prefix')
    return name.removeprefix(prefix)


def u32(data, offset):
    if offset < 0 or offset + 4 > len(data):
        raise ValueError("Truncated binary field")
    return struct.unpack_from(">I", data, offset)[0]


def extent(data, offset, size):
    if offset < 0 or size < 0 or offset > len(data) or size > len(data) - offset:
        raise ValueError("Binary extent outside input")
    return data[offset:offset + size]


def decompress(data, *, work=None):
    if data[:4] != b"Yaz0":
        return data
    if work is not None:
        # Only source preparation supplies a work directory. Players use
        # the binding already staged with the handheld client.
        from prepare_decoder import prepare_decoder
        prepare_decoder(work)
    from recomp_compression import YAZ0, decode
    return decode(YAZ0, data, 32 << 20, allow_empty=True)[0]


def fsys_rels(data, *, work=None):
    """Read only module members from a declared FSYS archive."""
    if data[:4] != b'FSYS' or u32(data, 0x20) != len(data):
        raise ValueError('Invalid FSYS header/size')
    count = u32(data, 0x0c)
    table = u32(data, u32(data, 0x18))
    extent(data, table, count * 4)
    seen = set()
    remaining = 32 << 20
    for index in range(count):
        entry = u32(data, table + index * 4)
        if (u32(data, entry) >> 8) & 0xff != 0x1c:
            continue
        start = u32(data, entry + 0x24)
        end = data.find(b'\0', start, start + 256)
        if end <= start:
            raise ValueError('Invalid FSYS module name')
        name = data[start:end].decode('ascii') + '.rel'
        if name in seen:
            raise ValueError('Duplicate FSYS module: ' + name)
        seen.add(name)
        size = u32(data, entry + 8)
        if not 0 < size <= remaining:
            raise ValueError('Invalid FSYS module size')
        remaining -= size
        payload = extent(data, u32(data, entry + 4), u32(data, entry + 0x14))
        if u32(data, entry + 0x0c) & 0x80000000:
            if (payload[:4] != b'LZSS' or u32(payload, 4) != size or
                    u32(payload, 8) != len(payload) or len(payload) <= 16):
                raise ValueError('Invalid FSYS LZSS header')
            if work is not None:
                from prepare_decoder import prepare_decoder
                prepare_decoder(work)
            # The raw stream uses the same zero-filled 4096-byte dictionary
            # and initial write position (0xfee) as full-window Saxman.
            from recomp_compression import SAXMAN, decode
            payload, _ = decode(SAXMAN, payload[16:], size, expected=size,
                                saxman_full_window=True)
        elif len(payload) != size:
            raise ValueError('Invalid uncompressed FSYS module extent')
        yield name, payload
    if not seen:
        raise ValueError('No REL members in declared FSYS archive')


def u8_rels(data, *, work=None):
    """Read REL members from a declared, uncompressed Nintendo U8 archive."""
    if u32(data, 0) != 0x55AA382D:
        raise ValueError("Invalid U8 magic")
    root, size, payload = struct.unpack(">III", extent(data, 4, 12))
    if not (0x20 <= root <= root + size <= payload <= len(data)):
        raise ValueError("Invalid U8 table bounds")
    count = u32(data, root + 8)
    if u32(data, root) != 0x01000000 or not 1 <= count <= size // 12:
        raise ValueError("Invalid U8 root")
    names = extent(data, root + count * 12, size - count * 12)
    seen = set()
    for index in range(1, count):
        entry, offset, length = struct.unpack_from(">III", data, root + 12 * index)
        if entry >> 24 == 1:
            continue
        start = entry & 0xffffff
        end = names.find(bytes(1), start)
        if entry >> 24 or end <= start or not payload <= offset <= len(data) - length:
            raise ValueError("Invalid U8 file")
        if not names[start:end].endswith(b".rel"):
            continue
        name = names[start:end].decode("ascii")
        if name in seen or not 0 < length <= 1 << 20:
            raise ValueError("Invalid or duplicate U8 module")
        seen.add(name)
        yield name, extent(data, offset, length)


def archive_files(data, *, work=None):
    data = decompress(data, work=work)
    if data[:4] != b"RARC" or u32(data, 4) != len(data):
        raise ValueError("Invalid RARC header/size")
    info = u32(data, 8)
    payload = info + u32(data, 12)
    count = u32(data, info + 8)
    entries = info + u32(data, info + 12)
    strings = info + u32(data, info + 20)
    string_size = u32(data, info + 16)
    names = extent(data, strings, string_size)
    extent(data, entries, count * 20)
    seen = set()
    for index in range(count):
        entry = entries + index * 20
        flags, name_offset = struct.unpack_from(">HH", data, entry + 4)
        if flags & 0x0200:  # directory entries are indices, not file extents
            continue
        if name_offset >= len(names):
            raise ValueError("RARC filename outside string table")
        end = names.find(b"\0", name_offset)
        if end < 0:
            raise ValueError("Unterminated RARC filename")
        name = names[name_offset:end].decode("ascii")
        if "/" in name or "\\" in name or name in (".", "..") or name in seen:
            raise ValueError("Invalid/duplicate RARC filename")
        seen.add(name)
        yield name, extent(data, payload + u32(data, entry + 8), u32(data, entry + 12))


@dataclass
class Section:
    index: int
    code: bytes
    relocations: dict[int, int]


def executable_sections(data, *, function_native=False):
    module_id, count, table, version = (u32(data, o) for o in (0, 12, 16, 28))
    if not module_id or not 1 <= count <= 64 or not 1 <= version <= 3:
        raise ValueError("Invalid REL header")
    extent(data, table, count * 8)
    sections = [struct.unpack_from(">II", data, table + i * 8) for i in range(count)]
    codes = {}
    for index, (offset, size) in enumerate(sections):
        if offset & 1 and size:
            if size % 4 or offset & 2:
                raise ValueError("Unaligned executable REL section")
            codes[index] = Section(index, extent(data, offset & ~3, size), {})
    imports, import_size = u32(data, 0x28), u32(data, 0x2C)
    if import_size % 8:
        raise ValueError("Invalid REL import table")
    extent(data, imports, import_size)
    for imp in range(imports, imports + import_size, 8):
        cursor = u32(data, imp + 4)
        section, offset = None, 0
        for _ in range(len(data) // 8 + 1):
            delta, kind, target_section, addend = struct.unpack(">HBBI", extent(data, cursor, 8))
            cursor += 8
            if kind == 203:  # R_DOLPHIN_END
                break
            if kind == 202:  # R_DOLPHIN_SECTION
                section, offset = target_section, 0
                if section >= count:
                    raise ValueError("REL relocation selects invalid section")
                continue
            offset += delta
            if kind in (0, 201):
                continue
            if section is None or offset >= sections[section][1]:
                raise ValueError("REL relocation outside section")
            if section not in codes:
                continue
            code = codes[section]
            word_offset = offset & ~3
            opcode = u32(code.code, word_offset) >> 26
            local_branch = (function_native and kind == 11 and offset % 4 == 0 and opcode == 16
                            and not (u32(code.code, word_offset) & 2)
                            and u32(data, imp) == module_id and target_section == section
                            and addend % 4 == 0 and addend < len(code.code)
                            and -0x8000 <= addend - offset <= 0x7ffc)
            if not (local_branch or
                    (kind == 4 and offset % 4 == 2 and (opcode in (13, 14) or 32 <= opcode <= 55 or
                                                       (function_native and opcode == 24))) or
                    ((kind == 6 or (function_native and kind == 5)) and offset % 4 == 2 and opcode == 15) or
                    (kind == 10 and offset % 4 == 0 and opcode == 18)):
                raise ValueError(f"Unsupported executable REL relocation {kind}/opcode {opcode}")
            if word_offset in code.relocations:
                raise ValueError("Duplicate instruction relocation")
            code.relocations[word_offset] = kind
        else:
            raise ValueError("Unterminated REL relocation stream")
    return module_id, list(codes.values())
