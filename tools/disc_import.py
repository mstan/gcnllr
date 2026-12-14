# SPDX-License-Identifier: MIT
"""Read-only GameCube image import for the launcher, Play and replay."""
import hashlib
import struct
import sys
import tempfile
import zlib
from pathlib import Path

CISO = b"CISO"
GCZ = b"\x01\xc0\x0b\xb1"
MAX_BLOCK = 32 << 20
CHUNK = 1 << 20
DISC_SIZE = 1459978240


def read_exact(source, size):
    data = source.read(size)
    if len(data) != size:
        raise ValueError("Incomplete GameCube disc image.")
    return data


def content_digest(image, ranges):
    # The build supplies all boundaries. A damaged input cannot redefine them.
    digest = hashlib.sha256()
    for start, end in ranges:
        image.seek(start)
        while start < end:
            data = read_exact(image, min(end - start, CHUNK))
            digest.update(data)
            start += len(data)
    return digest.hexdigest()


def ciso_blocks(source, length, total):
    # GameCube CISO is a sparse block map, distinct from PSP's CSO.
    block, = struct.unpack("<I", read_exact(source, 4))
    bitmap = read_exact(source, 0x8000 - 8)
    if not 0 < block <= MAX_BLOCK or len(bitmap) * block < total:
        raise ValueError("Unsupported GameCube CISO block size.")
    count = (total + block - 1) // block
    if bitmap[0] != 1 or max(bitmap) > 1 or any(bitmap[count:]):
        raise ValueError("Invalid GameCube CISO block map.")
    padded = 0x8000 + sum(bitmap) * block
    tail = count * block - total if bitmap[count - 1] else 0
    if length not in (padded, padded - tail):
        raise ValueError("GameCube CISO data does not match its block map.")
    zeros = bytes(block)
    for index, present in enumerate(bitmap[:count]):
        size = min(block, total - index * block)
        yield read_exact(source, size) if present else zeros[:size]


def gcz_blocks(source, length, total):
    _, packed, logical, block, count = struct.unpack("<IQQII", read_exact(source, 28))
    if (logical != total or not 2048 <= block <= MAX_BLOCK or
            count != (total + block - 1) // block or length != 32 + 12 * count + packed):
        raise ValueError("Invalid GCZ size or block count.")
    offsets = read_exact(source, 8 * count)
    checksums = read_exact(source, 4 * count)
    raw = 1 << 63
    position = 0
    for index in range(count):
        pointer, = struct.unpack_from("<Q", offsets, index * 8)
        end = (struct.unpack_from("<Q", offsets, (index + 1) * 8)[0] & (raw - 1)
               if index + 1 < count else packed)
        if (pointer & (raw - 1)) != position or not position < end <= min(packed, position + block + 64):
            raise ValueError("Invalid GCZ block offset.")
        data = read_exact(source, end - position)
        position = end
        if zlib.adler32(data) != struct.unpack_from("<I", checksums, index * 4)[0]:
            raise ValueError("GCZ block checksum failed.")
        if not pointer & raw:
            decoder = zlib.decompressobj()
            try:
                data = decoder.decompress(data, block + 1)
            except zlib.error as error:
                raise ValueError("Damaged GCZ compressed block.") from error
            if not decoder.eof or decoder.unused_data:
                raise ValueError("Invalid GCZ compressed block.")
        size = min(block, total - index * block)
        if len(data) not in (size, block):
            raise ValueError("Incorrect GCZ block length.")
        yield data[:size]


def blocks(source, total):
    length = source.seek(0, 2)
    source.seek(0)
    magic = read_exact(source, 4)
    if magic == CISO:
        yield from ciso_blocks(source, length, total)
    elif magic == GCZ:
        yield from gcz_blocks(source, length, total)
    else:
        # Some converters stop at the last stored block or round up to its end.
        if length > total + MAX_BLOCK:
            raise ValueError("This image is too large for a GameCube disc.")
        source.seek(0)
        for start in range(0, total, CHUNK):
            size = min(CHUNK, total - start)
            yield read_exact(source, min(size, max(0, length - start))).ljust(size, b"\0")
        if length > total and any(read_exact(source, length - total)):
            raise ValueError("Unexpected data beyond the GameCube disc.")


def verify(path, title, content):
    import workflow_support as workflow
    if not content:
        return workflow.validate_original_identity(path, title)
    if path.stat().st_size != title.get("disc_size", DISC_SIZE):
        raise ValueError("Incomplete GameCube image.")
    identity = workflow.identity(path)
    if identity["sha256"] != title["disc_sha256"]:
        with path.open("rb") as image:
            if (content["original"] != title["disc_sha256"] or not content["ranges"] or
                    content_digest(image, content["ranges"]) != content["sha256"]):
                raise ValueError("The game files or revision differ from the supported disc.")
    # Preserve the actual mounted SHA-256 for netplay and recordings.
    return identity


def import_disc(path, title, content, profile):
    """Called under the profile lock. Never replace the player's input."""
    total = title.get("disc_size", DISC_SIZE)
    info = path.stat()
    with path.open("rb") as source:
        compressed = source.read(4) in (CISO, GCZ)
        if not compressed and (info.st_size == total or not content):
            return path, verify(path, title, content)
        if not compressed and info.st_size < content["ranges"][-1][1]:
            raise ValueError("The image ends before the last game file.")
        folder = profile / "disc-cache"
        folder.mkdir(exist_ok=True)
        key = hashlib.sha256(str((path, info.st_size, info.st_mtime_ns, total)).encode()).hexdigest()
        cached = folder / (key + ".iso")
        if cached.is_file():
            try:
                return cached, verify(cached, title, content)
            except ValueError:
                pass  # Recreate a damaged cache entry from the original.
        output = tempfile.NamedTemporaryFile(dir=folder, delete=False)
        pending = Path(output.name)
        try:
            with output:
                for data in blocks(source, total):
                    output.write(data)
            identity = verify(pending, title, content)
            pending.replace(cached)
            identity["path"] = str(cached.resolve())
            return cached, identity
        finally:
            pending.unlink(missing_ok=True)


if __name__ == "__main__":
    # Binary header only. The launcher checks the same fields as a raw ISO.
    try:
        with Path(sys.argv[1]).open("rb") as source:
            sys.stdout.buffer.write(next(blocks(source, int(sys.argv[2])))[:0x440])
    except (OSError, ValueError):
        sys.exit(1)
