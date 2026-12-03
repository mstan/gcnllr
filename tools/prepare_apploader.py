# SPDX-License-Identifier: MIT
"""Compile disc apploader bytes; activation requires exact live RAM content."""
import argparse
import json
from pathlib import Path
import struct
import shutil
import sys
import zlib
from common import ROOT, digest, environment, run, work_root, write_json


def prepare(work: Path, compiler: Path, image: Path, jobs=2, captures: Path | None = None,
            *, text_size: int | None = None,
            callbacks: tuple[tuple[int, int, int], ...] = ()):
    base = work / "reference/bootmodules"
    identity = {"apploader": digest(image), "compiler": digest(compiler), "version": 1}
    stamp = base / "identity.json"
    module = base / "module"
    data = image.read_bytes()
    if len(data) < 32:
        raise ValueError("Truncated disc apploader")
    entry, code_size, trailer_size = struct.unpack_from(">3I", data, 16)
    payload = data[32:]
    if (len(payload) != code_size + trailer_size or not 0 < len(payload) <= 0x200000 or
            not 0x81200000 <= entry < 0x81200000 + code_size):
        raise ValueError("Unsupported or invalid disc apploader layout")
    range_options = []
    compile_size = len(payload)
    if text_size is not None:
        # The apploader header's section can contain mutable data after the
        # final instruction. A verified text extent excludes that data.
        if not entry - 0x81200000 < text_size <= code_size or text_size % 4:
            raise ValueError("Invalid apploader text extent")
        compile_size = text_size
        identity["text_size"] = text_size
        if text_size % 4096:
            address = 0x81200000 + (text_size & ~4095)
            range_options.extend(("--page-range", hex(address), "0", str(text_size % 4096)))
    pages = base / ("pages" if text_size is None else f"text-{text_size:x}-pages")
    pages.mkdir(parents=True, exist_ok=True)
    if captures:
        for candidate in captures.glob("*.bin"):
            address, checksum = candidate.stem.split("_")
            address = int(address, 16)
            content = candidate.read_bytes()
            # Guest-installed IPL callbacks and relocated title modules may
            # also share pages with mutable data. Only actual captured cached
            # MEM1 code is eligible; physical vectors have a separate module.
            if not 0x80000000 <= address < 0x81800000:
                continue
            if len(content) != 4096 or zlib.crc32(content) != int(checksum, 16):
                raise ValueError(f"Corrupt executed apploader page: {candidate.name}")
            shutil.copyfile(candidate, pages / candidate.name.lower())
    # Compile the disc's bytes, not a canned machine snapshot. Last-page zero
    # padding is only a candidate: different live contents fail verification.
    for offset in range(0, compile_size, 4096):
        page = payload[offset:min(offset+4096, compile_size)].ljust(4096, b"\0")
        (pages / f"{0x81200000+offset:08x}_{zlib.crc32(page):08x}.bin").write_bytes(page)
    if callbacks:
        identity["callbacks"] = [list(callback) for callback in callbacks]
    callback_pages = set()
    for address, file_offset, size in callbacks:
        page_address = address & ~4095
        offset = address - page_address
        if (page_address in callback_pages or
                not 0x80000000 <= page_address < 0x81800000 or
                0x81200000 <= page_address < 0x81200000 + len(payload) or
                address % 4 or file_offset % 4 or size % 4 or
                not 0 < size <= 4096 - offset or
                not 32 <= file_offset <= 32 + code_size - size):
            raise ValueError("Invalid copied apploader callback")
        callback_pages.add(page_address)
        # Only the copied code comes from the disc. The runtime matches that
        # code in live RAM after the guest installs the callback.
        page = bytearray(4096)
        page[offset:offset+size] = data[file_offset:file_offset+size]
        (pages / f"{page_address:08x}_{zlib.crc32(page):08x}.bin").write_bytes(page)
        range_options.extend(("--page-range", hex(page_address), str(offset), str(size)))
    identity["page_variants"] = {p.name: digest(p) for p in sorted(pages.glob("*.bin"))}
    if (stamp.is_file() and json.loads(stamp.read_text()) == identity and
            (module / "overlay_module_tables.inc").is_file()):
        return module
    journal = base / "static-input.jsonl"
    journal.write_text("")
    run([sys.executable, ROOT / "third_party/lle/runtime/tools/gen_overlay_module.py",
         "--journal", journal, "--pages", pages, "--dolrecomp", compiler,
         "--output", module, "--top-pages", "0", "--jobs", jobs, *range_options],
        env=environment(work), log=base / "generate.log")
    write_json(stamp, identity)
    return module


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work-root", required=True)
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--image", type=Path, required=True)
    parser.add_argument("--compiler", type=Path, required=True)
    parser.add_argument("--captures", type=Path)
    args = parser.parse_args()
    work = work_root(args.work_root)
    print(prepare(work, args.compiler,
                  args.image, args.jobs, args.captures))


if __name__ == "__main__":
    main()
