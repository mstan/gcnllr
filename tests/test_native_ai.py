# SPDX-License-Identifier: MIT
"""Compile the common AI device against the independent maintained floor."""
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]


class NativeAiContract(unittest.TestCase):
    def test_floor_and_native_device(self):
        cc=os.environ.get('CC') or shutil.which('gcc') or shutil.which('clang')
        if not cc:self.skipTest('A C compiler is required')
        floor=ROOT/'third_party/lle/runtime'
        with tempfile.TemporaryDirectory(prefix='gcnllr-ai-') as temporary:
            out=Path(temporary);(out/'ai').mkdir();(out/'debug').mkdir()
            # CPUState is an unused callback argument in ai.c. Keep the actual
            # register/clock source unchanged and remove only its CPU executor
            # header dependency for this independent device comparison.
            header=(floor/'include/ai/ai.h').read_text()
            anchor='#include "cpu/cpu.h"'
            self.assertEqual(header.count(anchor),1)
            (out/'ai/ai.h').write_text(header.replace(anchor,
                '#include "common/scalars.h"\ntypedef struct CPUState CPUState;'))
            (out/'debug/rings.h').write_text('''#pragma once
#define GCN_EV_IRQ_RAISE 1
#define GCN_EV_IRQ_CLEAR 2
static inline void gcn_ring_event(unsigned a,unsigned b,unsigned c,unsigned d)
{(void)a;(void)b;(void)c;(void)d;}
''')
            exe=out/('contract.exe' if os.name=='nt' else 'contract')
            args=[cc,'-std=c11','-O2','-Wall','-Wextra','-Werror','-I'+str(out),
                '-I'+str(ROOT/'include'),'-I'+str(floor/'include'),
                str(ROOT/'src/native_audio/ai.c'),str(floor/'src/ai.c'),
                str(ROOT/'tests/test_native_ai.c'),'-o',str(exe)]
            built=subprocess.run(args,capture_output=True,text=True)
            self.assertEqual(built.returncode,0,built.stdout+built.stderr)
            ran=subprocess.run([str(exe)],capture_output=True,text=True)
            self.assertEqual(ran.returncode,0,ran.stdout+ran.stderr)
            self.assertIn('20000 independent floor comparisons',ran.stdout)


if __name__=='__main__':unittest.main()
