# SPDX-License-Identifier: GPL-3.0-or-later
"""Compile donor-transformed call/return code and compare the reference loop."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools'))
from firmware_direct_calls import DirectCalls, HEADER, RUNTIME

CALLER = '''#include "../generated.h"
// pc_table_81304000[8]
void func_81304000(CPUState* ctx) {
    if(ctx->pc==0x81304004u)goto label_81304004;
    if(ctx->cycle_budget+ctx->downcount<1)return;
    --ctx->downcount;
    // 81304000: bl      0x81308000
    {
            ctx->lr = 0x81304004u;
            ctx->pc = 0x81308000u;
            return;
    }
label_81304004:
    if(ctx->cycle_budget+ctx->downcount<1)return;
    --ctx->downcount;++ctx->value;ctx->pc=0x80000000u;return;
}
'''
CALLEE = '''#include "../generated.h"
// pc_table_81308000[8]
void func_81308000(CPUState* ctx) {
    if(ctx->cycle_budget+ctx->downcount<2)return;
    ctx->downcount-=2;ctx->value+=7;ctx->pc=ctx->lr;return;
}
'''
TYPES = '''#ifndef TYPES_H
#define TYPES_H
#include <stdbool.h>
#include <stdint.h>
typedef uint32_t u32;typedef uint64_t u64;
typedef struct CPUState {u32 pc,lr,exception,value;int64_t downcount,cycle_budget;void* host_call;} CPUState;
void func_81304000(CPUState*);void func_81308000(CPUState*);
#endif
'''
HARNESS = '''#include "generated.h"
#include <stdio.h>
static CPUState bw_guest_cpu;
static void* owner;
static unsigned blocked;
static bool edge(void* user,CPUState* cpu,u32 address) {
    (void)user;(void)cpu;
    return blocked && address==0x81308000u;
}
static bool (*owner_boundary)(void*,CPUState*,u32)=edge;
static bool covered(u32 a) {return (a>=0x81304000u && a<0x81304020u)||(a>=0x81308000u && a<0x81308020u);}
static void bw_gather_pipe_drain(void){}
''' + RUNTIME + '''
int main(void) {
    for(unsigned budget=1;budget<=8;++budget)for(blocked=0;blocked<=1;++blocked)
    for(unsigned depth=0;depth<=32;depth+=32)for(unsigned hook=0;hook<=1;++hook) {
        bw_guest_cpu=(CPUState){.pc=0x81304000u,.cycle_budget=budget};
        bw_guest_cpu.host_call=(void*)(uintptr_t)hook;
        gcn_ipl_direct_depth=depth;
        for(unsigned step=0;step<20;++step) {
            CPUState* c=&bw_guest_cpu;
            if(step && (c->exception || c->downcount<=-c->cycle_budget || edge(NULL,c,c->pc)))break;
            if(c->host_call && c->pc==0x81308000u) {
                if(c->cycle_budget+c->downcount<2)break;
                c->downcount-=2;c->value+=17;c->pc=c->lr;
            }else if(c->pc==0x81304000u || c->pc==0x81304004u)func_81304000(c);
            else if(c->pc==0x81308000u)func_81308000(c);
            else break;
        }
        printf("%u %u %u %u %x %x %u %lld %u\\n",budget,blocked,depth,hook,
            bw_guest_cpu.pc,bw_guest_cpu.lr,bw_guest_cpu.value,
            (long long)bw_guest_cpu.downcount,bw_guest_cpu.exception);
    }
    return 0;
}
'''


class NativeCalls(unittest.TestCase):
    def test_direct_calls_preserve_returns_budgets_owner_boundaries_and_depth(self):
        compiler = Path('C:/msys64/mingw64/bin/gcc.exe') if os.name == 'nt' else \
            Path(shutil.which('cc') or '/missing')
        if not compiler.is_file():
            self.skipTest('A C compiler is required')
        env = dict(os.environ)
        env['PATH'] = str(compiler.parent) + os.pathsep + env.get('PATH', '')
        with tempfile.TemporaryDirectory(prefix='gcnllr-native-call-contract-') as temporary:
            root = Path(temporary)
            (root / 'chunks').mkdir()
            (root / 'generated.h').write_text(TYPES)
            (root / 'module-direct-calls.h').write_text(HEADER)
            sources = {'caller.c': CALLER, 'callee.c': CALLEE}
            for name, text in sources.items():
                (root / 'chunks' / name).write_text(text)
            plan = DirectCalls(root, list(sources))
            self.assertEqual(plan.resolve(0x81308000), 0x81308000)
            self.assertIsNone(plan.resolve(0x81200000))
            self.assertIsNone(plan.resolve(0x80304000))  # Donor title ranges are not inherited.
            (root / 'main.c').write_text(HARNESS)
            outputs = []
            for native in (False, True):
                for name, text in sources.items():
                    if native:
                        text, count = plan.transform(text, name)
                        self.assertEqual(count, int(name == 'caller.c'))
                    (root / 'chunks' / name).write_text(text)
                binary = root / ('native.exe' if native else 'reference.exe')
                subprocess.run([str(compiler), '-std=c11', '-O2', '-I', str(root),
                    str(root / 'main.c'), *(str(root / 'chunks' / n) for n in sources),
                    '-o', str(binary)], env=env, check=True, capture_output=True, timeout=60)
                outputs.append(subprocess.check_output([str(binary)], env=env, text=True, timeout=15))
            self.assertEqual(outputs[0], outputs[1])
            self.assertEqual(len(outputs[1].splitlines()), 64)


if __name__ == '__main__':
    unittest.main()
