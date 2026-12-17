# SPDX-License-Identifier: MIT
"""Check source-only staging and pinned donor identities before a commit/release."""
import json
from pathlib import Path
import subprocess
import sys
from common import ROOT


def main():
    files = subprocess.check_output(["git", "ls-files", "--cached", "-z"], cwd=ROOT).decode().split("\0")
    forbidden = {".iso", ".gcm", ".rvz", ".wbfs", ".ciso", ".gcz", ".cgz", ".bin", ".raw", ".gci",
                 ".gcnsnap", ".gpr", ".exe", ".dll", ".obj", ".o", ".pdb", ".profraw"}
    failures = [path for path in files if path and
                (Path(path).suffix.lower() in forbidden or ".rep/" in path or "/generated/" in path)]
    lock = json.loads((ROOT / "donors.lock.json").read_text())
    for name in ("aurora", "bluewake", "powerpc_core", "machine_core", "dsp_core", "input_core", "presentation_core", "image_core"):
        donor = lock[name]
        path = ROOT / donor["path"]
        actual = subprocess.check_output(["git", "-C", path, "rev-parse", "HEAD"], text=True).strip()
        expected=donor.get('commit')
        if expected is None:
            if name=='dsp_core':
                parent=ROOT/'third_party/lle/runtime';relative='dsp_lle'
            else:parent=ROOT;relative=donor['path']
            expected=subprocess.check_output(['git','-C',str(parent),'rev-parse','HEAD:'+relative],text=True).strip()
        if actual != expected:
            failures.append(f"{name}: pin mismatch {actual}")
        dirty = subprocess.check_output(["git", "-C", path, "status", "--porcelain", "--untracked-files=no"], text=True)
        if dirty.strip():
            failures.append(f"{name}: pinned source has unrecorded modifications")
        if not (path / "LICENSE").is_file():
            failures.append(f"{name}: missing LICENSE")
    for relative in ("third_party/lle/LICENSE", "third_party/lle/THIRD_PARTY_NOTICES.md",
                     "third_party/lle/recompiler/UPSTREAM.md", "third_party/lle/runtime/dsp_lle/UPSTREAM.md"):
        if not (ROOT / relative).is_file():
            failures.append(f"missing provenance: {relative}")
    if failures:
        raise SystemExit("Source audit failed:\n" + "\n".join(failures))
    print(f"Source audit passed: {len([p for p in files if p])} index entries; donor pins and notices present")


if __name__ == "__main__":
    main()
