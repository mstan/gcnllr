# SPDX-License-Identifier: MIT
"""Run the portable native vertex-layout contract through normal test discovery."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest


class NativeVertexPlan(unittest.TestCase):
    def test_indexed_and_direct_layout_contract(self):
        mingw = Path('C:/msys64/mingw64/bin/g++.exe')
        compiler = str(mingw) if os.name == 'nt' and mingw.is_file() else \
            shutil.which('g++') or shutil.which('clang++')
        if not compiler:
            self.skipTest('A C++20 compiler is required for the native contract')
        source = Path(__file__).with_suffix('.cpp')
        env = dict(os.environ)
        env['PATH'] = str(Path(compiler).parent) + os.pathsep + env.get('PATH', '')
        with tempfile.TemporaryDirectory(prefix='gcnllr-vertex-contract-') as temporary:
            binary = Path(temporary) / ('contract.exe' if os.name == 'nt' else 'contract')
            subprocess.run([compiler, '-std=c++20', '-O2', '-Wall', '-Wextra', '-Werror',
                            str(source), '-o', str(binary)], check=True, env=env,
                           capture_output=True, timeout=60)
            result = subprocess.run([str(binary)], check=True, env=env,
                                    capture_output=True, text=True, timeout=15)
            self.assertIn('both endian orders, extents, bounds and overflow pass', result.stdout)


if __name__ == '__main__':
    unittest.main()
