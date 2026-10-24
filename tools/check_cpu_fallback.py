# SPDX-License-Identifier: MIT
"""Exercise real dispatch policy, interpreter retirement and durable miss capture."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import zlib
from cpu_coverage import summarize_journal


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--executable", type=Path, required=True)
    parser.add_argument("--mode", choices=("fallback", "strict"), required=True)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    pages = args.out / "pages"
    pages.mkdir(exist_ok=True)
    journal = args.out / "native-misses.jsonl"
    # Only this test's known disposable journal; no user/session evidence.
    journal.unlink(missing_ok=True)
    env = dict(os.environ, GCN_INTERP_JOURNAL=str(journal), GCN_INTERP_BLOB_DIR=str(pages),
               GCN_INTERP_LOG_NATIVE_MISSES="1")
    subprocess.run([str(args.executable)], env=env, check=True, timeout=30)
    summary = summarize_journal(journal)
    expected = (0, 1) if args.mode == "strict" else (3, 2)
    assert summary["journal_complete"] and summary["zero_fallback"] is False, summary
    assert (summary["interpreter_instructions"], summary["unique_native_misses"]) == expected, summary
    for miss in summary["misses"]:
        data = (args.out / miss["blob"]).read_bytes()
        assert len(data) == 4096 and f"{zlib.crc32(data):08x}" == miss["page_crc32"], miss
        assert miss["pc"] == "0x80001004" and miss["op"] == "addi", miss
    (args.out / "result.json").write_text(json.dumps(summary, indent=2)+"\n")


if __name__ == "__main__":
    main()
