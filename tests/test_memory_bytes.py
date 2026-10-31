# SPDX-License-Identifier: MIT
"""Compile the exact-byte owner fixture; execute under a build/test reservation."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]


class ExactByteOwner(unittest.TestCase):
    def test_exact_index_preserves_existing_owner_contract(self):
        compiler=os.environ.get('GCNLLR_TEST_CC')
        if not compiler and os.name=='nt':
            candidate=Path('C:/msys64/mingw64/bin/gcc.exe')
            if candidate.is_file():compiler=str(candidate)
        compiler=compiler or shutil.which('gcc') or shutil.which('clang')
        if not compiler:self.skipTest('Native C compiler unavailable')
        compiler=str(Path(compiler).resolve())
        with tempfile.TemporaryDirectory(prefix='gcnllr-byte-owner-') as temporary:
            executable=Path(temporary)/('contract.exe' if os.name=='nt' else 'contract')
            commands=([compiler,'-std=c11','-O2','-DGCNLLR_MEMORY_FIXED=1',
                '-DGCNLLR_MEMORY_BYTES=1','-DGCNLLR_MEMORY_EAGER=0','-DGCNLLR_RESIDENT_SLICES=1',
                '-I'+str(ROOT/'include'),str(ROOT/'tests/test_memory_bytes.c'),
                str(ROOT/'src/recompcore/memory_access.c'),str(ROOT/'src/recompcore/resident_memory.c'),
                '-o',str(executable)],[str(executable)])
            for command in commands:
                result=subprocess.run(command,capture_output=True,text=True,timeout=90)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)


if __name__=='__main__':unittest.main()
