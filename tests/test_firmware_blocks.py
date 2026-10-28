# SPDX-License-Identifier: MIT
"""Execute original/prepared static blocks across budget/refund boundaries."""
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile
import unittest

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from firmware_blocks import transform

PREFIX=r'''#include <stdint.h>
#include <stdbool.h>
#include <assert.h>
#include <string.h>
typedef uint32_t u32;
typedef int64_t s64;
typedef struct CPUState {
    u32 pc,gpr[4],ram[8],trace[128],count,change;
    s64 cycle_budget,cycle_deadline_budget,downcount;
    u32 cycle_observation_suffix;
} CPUState;
#define DOLRECOMP_C_LOOP_CYCLE_BUDGET (ctx->cycle_budget)
static bool dolrecomp_block_can_precharge(const CPUState* ctx,u32 cycles) {
    if(ctx->cycle_deadline_budget<=0)return true;
    s64 remain=ctx->cycle_deadline_budget+ctx->downcount;
    return remain>=0 && (uint64_t)remain>=cycles;
}
static bool dolrecomp_charge_precise(CPUState* ctx,u32 cycles,u32 pc) {
    if(ctx->downcount<=-ctx->cycle_budget){ctx->pc=pc;return false;}
    ctx->downcount-=cycles;return true;
}
static u32 observe(CPUState* ctx) {
    assert(ctx->count+3<128);
    ctx->trace[ctx->count++]=ctx->pc;
    ctx->trace[ctx->count++]=(u32)ctx->downcount;
    ctx->trace[ctx->count++]=ctx->cycle_observation_suffix;
    if(ctx->change)ctx->cycle_deadline_budget=ctx->change;
    return ctx->ram[ctx->gpr[0]&7];
}
'''
BODY=r'''#include "../generated.h"
void fixture(CPUState* ctx) {
    bool cycle_block_prepaid = false;
label_80001000:
    cycle_block_prepaid = dolrecomp_block_can_precharge(ctx, 4u);
    if (ctx->downcount <= -(s64)DOLRECOMP_C_LOOP_CYCLE_BUDGET) {
        ctx->pc = 0x80001000u;
        return;
    }
    ctx->downcount -= cycle_block_prepaid ? 4u : 1u;
    ctx->pc = 0x80001000u;
    ctx->gpr[0] += 1;
label_80001004:
    ctx->pc = 0x80001004u;
    if (!cycle_block_prepaid && !dolrecomp_charge_precise(ctx, 1u, 0x80001004u)) return;
    ctx->cycle_observation_suffix = cycle_block_prepaid ? 2u : 0u;
    ctx->gpr[1] = observe(ctx);
    if (cycle_block_prepaid &&
        ctx->cycle_deadline_budget > 0 &&
        (s64)ctx->cycle_observation_suffix > ctx->cycle_deadline_budget) {
        ctx->downcount += (s64)ctx->cycle_observation_suffix;
        cycle_block_prepaid = false;
    }
label_80001008:
    ctx->pc = 0x80001008u;
    if (!cycle_block_prepaid && !dolrecomp_charge_precise(ctx, 1u, 0x80001008u)) return;
    ctx->gpr[2] += ctx->gpr[1];
label_8000100C:
    ctx->pc = 0x8000100Cu;
    if (!cycle_block_prepaid && !dolrecomp_charge_precise(ctx, 1u, 0x8000100Cu)) return;
    ctx->cycle_observation_suffix = cycle_block_prepaid ? 0u : 0u;
    ctx->ram[ctx->gpr[0]&7] = observe(ctx) ^ ctx->gpr[2];
label_80001010:
    cycle_block_prepaid = dolrecomp_block_can_precharge(ctx, 2u);
    if (ctx->downcount <= -(s64)DOLRECOMP_C_LOOP_CYCLE_BUDGET) {
        ctx->pc = 0x80001010u;
        return;
    }
    ctx->downcount -= cycle_block_prepaid ? 2u : 1u;
    ctx->pc = 0x80001010u;
    ctx->gpr[3] = ctx->gpr[2] + 5;
label_80001014:
    ctx->pc = 0x80001014u;
    if (!cycle_block_prepaid && !dolrecomp_charge_precise(ctx, 1u, 0x80001014u)) return;
    ctx->gpr[3] ^= 9;
    ctx->pc = 0x80001018u;
    return;
}
'''
MAIN=r'''int main(void) {
    for(int budget=1;budget<=18;budget++)for(int deadline=0;deadline<=18;deadline++)
    for(int change=0;change<=6;change++)for(int spent=0;spent<=18;spent++) {
        CPUState a={0};a.cycle_budget=budget;a.cycle_deadline_budget=deadline;
        a.change=change;a.downcount=-spent;a.gpr[2]=21;
        for(int i=0;i<8;i++)a.ram[i]=i*3;
        CPUState b=a;original(&a);prepared(&b);
        assert(memcmp(&a,&b,sizeof(a))==0);
    }
    return 0;
}
'''


class PreparedBlocks(unittest.TestCase):
    def test_lean_memory_deadline_refunds_keep_observation_state(self):
        body=BODY.replace('    ctx->gpr[1] = observe(ctx);',
            '    // 80001004: lwz     r1, 0(r0)\n    ctx->gpr[1] = mem_read32(ctx, ctx->gpr[0]);')
        # The pinned generated dialect labels every instruction. These comments
        # delimit observations for the donor's RAM pass; this is not free-form C.
        for pc,statement in (('80001000','ctx->gpr[0] += 1;'),
                ('80001008','ctx->gpr[2] += ctx->gpr[1];'),
                ('8000100C','ctx->ram[ctx->gpr[0]&7] = observe(ctx) ^ ctx->gpr[2];'),
                ('80001010','ctx->gpr[3] = ctx->gpr[2] + 5;'),('80001014','ctx->gpr[3] ^= 9;')):
            body=body.replace('    '+statement,'    // '+pc+': fixture\n    '+statement)
        support=r'''
static u32 mem_read32(CPUState* ctx,u32 address) {
    return ctx->change ? observe(ctx):ctx->ram[address&7];
}
static u32 bw_read32_ato(bool* ool,CPUState* ctx,u32 pc,u32 suffix,u32 address) {
    if(ctx->change){*ool=true;ctx->pc=pc;ctx->cycle_observation_suffix=suffix;}
    return mem_read32(ctx,address);
}
'''
        prepared,count=transform(body,memory=True)
        self.assertEqual(count,2)
        self.assertIn('bw_read32_ato(&bw_ool',prepared)
        self.assertEqual(transform(prepared,memory=True),(prepared,0))
        self.compile_case(PREFIX+support,body,prepared)

    def test_exact_register_memory_pc_and_refund_observations(self):
        self.check_contract(False)

    def test_donor_lean_retains_register_memory_exit_pc_and_observation_pc(self):
        self.check_contract(True)

    def check_contract(self,lean):
        compiler=Path('C:/msys64/mingw64/bin/gcc.exe') if os.name=='nt' else Path(shutil.which('cc') or '/missing')
        if not compiler.is_file():self.skipTest('Native C compiler unavailable')
        prepared,count=transform(BODY,lean=lean)
        self.assertEqual(count,2)
        self.assertIn('goto bwslow_0_',prepared)
        self.compile_case(PREFIX,BODY,prepared)

    def compile_case(self,prefix,body,prepared):
        compiler=Path('C:/msys64/mingw64/bin/gcc.exe') if os.name=='nt' else Path(shutil.which('cc') or '/missing')
        if not compiler.is_file():self.skipTest('Native C compiler unavailable')
        original=body.replace('#include "../generated.h"','').replace('void fixture(','void original(')
        prepared=prepared.replace('#include "../generated.h"','').replace('void fixture(','void prepared(')
        with tempfile.TemporaryDirectory(prefix='gcnllr-block-contract-') as name:
            folder=Path(name);source=folder/'case.c';exe=folder/('case.exe' if os.name=='nt' else 'case')
            source.write_text(prefix+original+prepared+MAIN)
            env=dict(os.environ);env['PATH']=str(compiler.parent)+os.pathsep+env.get('PATH','')
            subprocess.run([str(compiler),'-std=c11','-O2',str(source),'-o',str(exe)],env=env,check=True,capture_output=True)
            subprocess.run([str(exe)],env=env,check=True,capture_output=True,timeout=20)

    def test_repeatable_and_unknown_state_transition_remains_original(self):
        prepared,count=transform(BODY)
        self.assertEqual(transform(prepared),(prepared,0))
        unknown=BODY.replace('    ctx->gpr[0] += 1;','    cycle_block_prepaid = false;\n    ctx->gpr[0] += 1;')
        output,count=transform(unknown)
        self.assertEqual(count,1)
        self.assertIn('    cycle_block_prepaid = false;\n    ctx->gpr[0] += 1;',output)

if __name__=='__main__':unittest.main()
