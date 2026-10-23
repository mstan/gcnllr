# SPDX-License-Identifier: MIT
"""Execute freshly generated relocatable native C against the ISA reference."""
import argparse
import os
from pathlib import Path
import struct
import subprocess
from common import ROOT


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", required=True)
    parser.add_argument("--cc", required=True)
    parser.add_argument("--runtime", required=True)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    # addis/addi, integer and FP loads/stores, addic., REL24 call, and an
    # unrelocated absolute branch. Live operands differ between test placements.
    words = [0x3C600000, 0x38630000, 0x38800000, 0x90830000, 0x80A30000,
             0xC0230000, 0xD0230000, 0x34C40000, 0x48000001, 0x48000102]
    image = args.out / "fixture.bin"
    image.write_bytes(struct.pack(">10I", *words))
    reloc = args.out / "relocations.txt"
    reloc.write_text("".join(f"{0x10000000 + i * 4:08X} {k}\n"
                            for i, k in enumerate([6, 4, 4, 4, 4, 4, 4, 4, 10])))
    subprocess.run([args.compiler, "--gamecube-ipl", str(image), str(args.out / "native"),
                    "--base", "0x10000000", "--entry", "0x10000000", "--symbol-suffix", "_fixture",
                    "--relocatable", str(reloc), "--chunk-instructions", "64"], check=True)
    chunks = list((args.out / "native/generated/chunks").glob("*.c"))
    exe = args.out / ("rel-codegen.exe" if os.name == "nt" else "rel-codegen")
    command = [args.cc, "-std=gnu11", "-O2", "-Werror=implicit-function-declaration", "-Werror=format",
               "-I" + str(ROOT / "third_party/lle/runtime/include"),
               str(ROOT / "tests/rel_codegen_fixture.c"), *map(str, chunks), args.runtime, "-o", str(exe)]
    if os.name != "nt":
        command.append("-lm")
    subprocess.run(command, check=True)
    subprocess.run([str(exe)], check=True)


if __name__ == "__main__":
    main()
