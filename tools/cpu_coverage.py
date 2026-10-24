# SPDX-License-Identifier: MIT
"""Development CPU policy and content-based native-miss reports."""
from __future__ import annotations
import json
from pathlib import Path


def add_cpu_options(parser):
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--strict", dest="coverage", action="store_false",
                       help="Use the separate native-only artifact; stop before interpreting a miss")
    modes.add_argument("--coverage", dest="coverage", action="store_true",
                       help="Native first, interpret and record misses (development default)")
    parser.set_defaults(coverage=True)


def receipt_path(work: Path, profile: str, coverage: bool, variant: str = "") -> Path:
    return work / "reference" / f"machine-{profile}{variant}{'' if coverage else '-strict'}.json"


def summarize_journal(path: Path) -> dict:
    misses = {}
    summary = None
    malformed = 0
    last_is_summary = False
    if path.is_file():
        with path.open(encoding="utf-8") as stream:
            for line in stream:
                last_is_summary = False
                try:
                    event = json.loads(line)
                    if event["event"] == "capture_begin":
                        misses.clear()
                        summary = None
                    elif event["event"] == "native_miss":
                        for name in ("pc", "lr", "page", "cycles"):
                            if type(event[name]) is not int or event[name] < 0:
                                raise ValueError("Invalid miss number")
                        for name in ("page_crc32", "raw", "op"):
                            if not isinstance(event[name], str):
                                raise ValueError("Invalid miss text")
                        key = (event["pc"], event["page_crc32"])
                        misses[key] = event
                    elif event["event"] == "summary":
                        for name in ("instructions", "unique_misses"):
                            if type(event[name]) is not int or event[name] < 0:
                                raise ValueError("Invalid summary count")
                        summary = event
                        last_is_summary = True
                except (ValueError, KeyError, TypeError):
                    malformed += 1
    complete = last_is_summary and summary is not None and not malformed and summary["unique_misses"] == len(misses)
    instructions = summary["instructions"] if summary else None
    count = summary["unique_misses"] if summary else len(misses)
    return {
        "journal_complete": complete, "malformed_lines": malformed,
        "interpreter_instructions": instructions, "unique_native_misses": count,
        "unique_pages": len({e["page"] for e in misses.values()}),
        "unique_page_versions": len({(e["page"], e["page_crc32"]) for e in misses.values()}),
        "zero_fallback": (instructions == 0 and count == 0) if complete else None,
        "misses": [{"pc": f"0x{e['pc']:08X}", "lr": f"0x{e['lr']:08X}",
                    "page": f"0x{e['page']:08X}", "page_crc32": e["page_crc32"],
                    "raw": e["raw"], "op": e["op"], "first_cycles": e["cycles"],
                    "blob": f"pages/{e['page']:08X}_{e['page_crc32'].upper()}.bin"}
                   for _, e in sorted(misses.items())],
    }
