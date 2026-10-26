# SPDX-License-Identifier: MIT
"""Compile relocated native operations and check actual architectural effects."""
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from native_rels import adapt,adapt_module_export,fixed_mem1_ranges,RELOCATED_HEADER,REL_CALL_HELPER

def run_checked(arguments,timeout):
    result=subprocess.run(arguments,capture_output=True,text=True,timeout=timeout)
    if result.returncode:
        raise AssertionError(f'Native contract command failed ({result.returncode}): {arguments}\n'
                             +result.stdout+result.stderr)

SOURCE='''
#include <assert.h>
#include <stdlib.h>
#include "core/cpu.h"
CPUState guest;
u32 gcn_native_rel_bias;
static u32 stored_address,stored_value,observed_cia;
static bool fp_guard(CPUState* c,u32 cia) {assert(c==&guest);observed_cia=cia;return true;}
static void capture_store(CPUState* c,u32 address,u32 value) {
    assert(c==&guest);stored_address=address;stored_value=value;
}
#define ctx (&guest)
void func_C0400100(CPUState* ctx_param) {
    const u32 pc = ctx->pc;
    if (pc >= 0xC0400100u && pc <= 0xC040010Cu) {
    ctx->downcount -= 7;
    ctx->pc = 0xC0400100u;
    // C0400100: lis r3, -16320
    ctx->gpr[3] = ((u32)(s32)(-16320) << 16);
    ctx->pc = 0xC0400104u;
    // C0400104: addi r3, r3, 256
    ctx->gpr[3] = ctx->gpr[3] + (u32)(s32)(256);
    ctx->pc = 0xC0400108u;
    // C0400108: stw r3, 256(r4)
    if (!fp_guard(ctx, 0xC0400108u)) return;
    {
        u32 ea = ctx->gpr[4] + (u32)(s32)(256);
        capture_store(ctx,ea,ctx->gpr[3]);
    }
    ctx->pc = 0xC040010Cu;
    // C040010C: bl 0xC0500100
    {
        ctx->lr = 0xC0400110u;
        ctx->pc = 0xC0500100u;
        return;
    }
    }
}
#undef ctx
'''
DIRECT='''
#include "gcnllr_relocated.h"
unsigned bw_direct_depth;
bool bw_direct_enabled=true,bw_host_skip_verify;
static bool failed,pending;
static u32 cause,mask;
const bool* bw_host_sources_dirty=&failed;
const bool* bw_host_decrementer_pending=&pending;
const u32* bw_host_pi_cause=&cause;
const u32* bw_host_pi_mask=&mask;
const volatile BwHostSkipFast* bw_host_skip_fast;
static unsigned approvals;
static bool deny_approval;
static bool allow(void* p,const CPUState* c,u32 a) {
    (void)p;(void)c;(void)a;++approvals;return !deny_approval;
}
BwHostCanSkipFn bw_host_can_skip=allow;
void* bw_host_can_skip_user;
static void fake_dol(CPUState* cpu) {(void)cpu;}
static unsigned native_mode;
static int selected_dispatch(CPUState* cpu,u32 address) {
    if(native_mode==3 && address==cpu->lr) {
        /* A recursive/coroutine callee can visit the caller's return address
         * while its own guest frame is still active. Execute that frame's
         * continuation before returning to the outer native caller. */
        cpu->gpr[1]+=32;cpu->gpr[6]++;cpu->downcount-=3;return 1;
    }
    if(address!=0x80328F40u && address!=0x80A00100u && address!=0x80A00104u)return 0;
    cpu->downcount-=3;cpu->gpr[7]++;
    if(native_mode==4)deny_approval=true;
    if(native_mode==3) {cpu->gpr[1]-=32;cpu->pc=cpu->lr;return 1;}
    if(native_mode==2) {cpu->exception=PPC_EXC_PROGRAM;return 1;}
    if(address==0x80A00100u)cpu->pc=address+4;
    else cpu->pc=cpu->lr;
    return 1;
}
BwChunkFn bw_find_chunk(u32 address) {return address==0x80328F40u || address==0xC0400100u?fake_dol:NULL;}
void bw_host_skip_verify_check(const CPUState* c,u32 a,bool b) {(void)c;(void)a;(void)b;abort();}
static void direct_contract(void) {
    assert(gcn_rel_direct_ready(&guest,0x80328F40u));
    assert(!gcn_rel_direct_ready(&guest,0xC0400100u));
    assert(!gcn_rel_direct_ready(&guest,0x80ADD274u));
    failed=true;assert(!gcn_rel_direct_ready(&guest,0x80328F40u));failed=false;
    guest.msr=PPC_MSR_EE;pending=true;assert(!gcn_rel_direct_ready(&guest,0x80328F40u));pending=false;
    cause=mask=4;assert(!gcn_rel_direct_ready(&guest,0x80328F40u));cause=mask=0;
    guest.exception=PPC_EXC_PROGRAM;assert(!gcn_rel_direct_ready(&guest,0x80328F40u));guest.exception=0;
    guest.cycle_budget=4;guest.downcount=-4;assert(!gcn_rel_direct_ready(&guest,0x80328F40u));
    guest.cycle_budget=0;guest.downcount=0;
}
static void approval_contract(void) {
    guest.exception=0;guest.msr=PPC_MSR_EE;guest.cycle_budget=100;
    guest.gpr[1]=32;guest.lr=0x80B00000u;native_mode=1;
    approvals=0;guest.downcount=0;guest.gpr[7]=0;
    assert(gcn_rel_call(&guest,0x80328F40u,guest.lr));
    assert(approvals==1 && guest.gpr[7]==1 && bw_direct_depth==0);
    approvals=0;guest.downcount=0;guest.gpr[7]=0;
    assert(gcn_rel_call(&guest,0x80A00100u,guest.lr));
    assert(approvals==2 && guest.gpr[7]==2 && bw_direct_depth==0);
    // Never reuse entry approval after any executed body. A subsequent loader
    // change/observer denial must stop before executing the next native body.
    approvals=0;native_mode=4;guest.downcount=0;guest.gpr[7]=0;
    assert(!gcn_rel_call(&guest,0x80A00100u,guest.lr));
    assert(approvals==2 && guest.gpr[7]==1 && guest.pc==0x80A00104u && bw_direct_depth==0);
    deny_approval=false;native_mode=1;
    // Preserve the former post-increment depth limit, including no dispatch.
    bw_direct_depth=BW_DIRECT_DEPTH_MAX-1;approvals=0;guest.gpr[7]=0;
    assert(!gcn_rel_call(&guest,0x80328F40u,guest.lr));
    assert(approvals==1 && guest.gpr[7]==0 && bw_direct_depth==BW_DIRECT_DEPTH_MAX-1);
    bw_direct_depth=0;
    approvals=0;pending=true;guest.pc=0x1234u;
    assert(!gcn_rel_call(&guest,0x80328F40u,guest.lr));
    assert(approvals==0 && guest.pc==0x1234u && bw_direct_depth==0);pending=false;
    approvals=0;guest.pc=0x5678u;
    assert(gcn_rel_call(&guest,guest.lr,guest.lr));
    assert(approvals==1 && guest.pc==guest.lr && bw_direct_depth==0);
    assert(!gcn_rel_call(NULL,0x80328F40u,guest.lr));
    guest.gpr[1]=0;guest.cycle_budget=0;guest.downcount=0;
}
'''
MAIN='''
int main(void) {
    direct_contract();
    approval_contract();
    static const u32 placements[]={0x80ADD274u,0x80700004u,0x817FE000u};
    static const u32 targets[]={0x808080F0u,0x8020FFF0u,0x81000004u};
    guest.ram=calloc(1,0x01800000);assert(guest.ram);
    for(unsigned a=0;a<3;a++)for(unsigned b=0;b<3;b++)for(int sign=-1;sign<=1;sign+=2) {
        const u32 actual=placements[a],data=targets[b],branch=actual+sign*0x100;
        const u32 p=actual&0x1FFFFFFFu;
        write_be32(guest.ram+p,0x3C600000u|((data+0x8000u)>>16));
        write_be32(guest.ram+p+4,0x38630000u|(data&0xFFFFu));
        write_be32(guest.ram+p+8,0x9064FFFCu);
        write_be32(guest.ram+p+12,0x48000001u|((branch-actual-12u)&0x03FFFFFCu));
        guest.pc=actual;guest.gpr[4]=data+4;guest.downcount=0;
        gcn_native_rel_bias=actual-0xC0400100u;
        func_C0400100(&guest);
        assert(guest.gpr[3]==data);
        assert(stored_address==data && stored_value==data);
        assert(observed_cia==actual+8);
        assert(guest.lr==actual+16 && guest.pc==branch);
        assert(guest.downcount==-7);
    }
    free(guest.ram);return 0;
}
'''
CONTINUATION='''
static void continuation_contract(void) {
    const u32 actual=0x80ADD274u,p=actual&0x1FFFFFFFu;
    gcn_native_rel_bias=actual-0xC0400100u;
    for(unsigned rel=0;rel<2;rel++) {
        const u32 target=rel ? 0x80A00100u:0x80328F40u;
        write_be32(guest.ram+p,0x3C608080u);write_be32(guest.ram+p+4,0x38630004u);
        write_be32(guest.ram+p+8,0x90640000u);
        write_be32(guest.ram+p+12,0x48000001u|((target-actual-12u)&0x03FFFFFCu));
        guest.pc=actual;guest.gpr[4]=0;guest.gpr[5]=0;guest.gpr[7]=0;guest.downcount=0;
        guest.cycle_budget=100;guest.msr=PPC_MSR_EE;native_mode=1;
        func_C0400100(&guest);
        assert(guest.pc==actual+20 && guest.lr==actual+16 && guest.gpr[5]==1);
        assert(guest.gpr[7]==(rel ? 2u:1u) && guest.downcount==-(7+(rel ? 6:3)));
        // A pending interrupt forces the ordinary native chassis continuation.
        pending=true;guest.pc=actual;guest.gpr[5]=0;guest.gpr[7]=0;guest.downcount=0;
        func_C0400100(&guest);pending=false;
        assert(guest.pc==target && guest.gpr[5]==0 && guest.gpr[7]==0);
        // Exception exit inside the callee must not run the caller continuation.
        native_mode=2;guest.pc=actual;guest.downcount=0;
        func_C0400100(&guest);assert(guest.exception && guest.pc==target && guest.gpr[5]==0);
        guest.exception=0;native_mode=1;
        // A spent budget likewise leaves the callee pending, without executing.
        guest.pc=actual;guest.cycle_budget=4;guest.downcount=0;guest.gpr[7]=0;
        func_C0400100(&guest);assert(guest.pc==target && guest.gpr[7]==0);
        guest.cycle_budget=0;guest.downcount=0;
    }
    bw_direct_enabled=false;guest.pc=actual;guest.gpr[7]=0;
    func_C0400100(&guest);assert(guest.gpr[7]==0);bw_direct_enabled=true;
    native_mode=3;guest.pc=actual;guest.gpr[1]=0;guest.gpr[5]=0;guest.gpr[6]=0;guest.downcount=0;
    func_C0400100(&guest);
    assert(guest.pc==actual+20 && guest.gpr[1]==0 && guest.gpr[5]==1 && guest.gpr[6]==1);
    assert(bw_direct_depth==0);
}
'''

DISPATCH_TABLES='''
static const StaticRecompRange s_chunk_ranges[] = {
    {0x80003100u, 0x80003108u},
    {0x80003108u, 0x80003110u},
    {0x80005000u, 0x80005008u},
    {0xC0400100u, 0xC0400108u},
};
'''
DISPATCH_FIXTURE='''
#include <assert.h>
#include "gcnllr/native_rel.h"
typedef void (*DolRecompFunction)(CPUState*);
static CPUState guest;
extern u32 gcn_native_rel_bias;
static unsigned lookups,resolutions,native_runs,original_runs,slow_runs,events;
static bool accept=true,replacement,host,extra;
static u32 expected_pc;
static void original_body(CPUState* cpu) {
    assert(cpu==&guest && cpu->pc==expected_pc);++original_runs;
}
static void rel_body(CPUState* cpu) {
    assert(cpu==&guest && cpu->pc==0x80A00100u);
    assert(gcn_native_rel_bias==0x80A00100u-0xC0400100u);++native_runs;
}
static DolRecompFunction bluewake_mod_extra_find(u32 address) {
    return extra && address==0x80A00100u ? original_body : NULL;
}
static DolRecompFunction dolrecomp_find_original(u32 address) {
    ++lookups;
    if(address==0xC0400100u)return rel_body;
    if((address>=0x80003100u && address<0x80003110u && !(address&3u)) ||
       (address>=0x80005000u && address<0x80005008u && !(address&3u)))return original_body;
    return bluewake_mod_extra_find(address);
}
static int dolrecomp_call(CPUState* cpu,u32 address) {
    cpu->pc=address;
    events=events*10+1;if(replacement)return 1;
    events=events*10+2;if(host)return 1;
    DolRecompFunction fn=dolrecomp_find_original(address);
    if(fn){fn(cpu);return 1;}
    ++slow_runs;return 0;
}
static bool resolve(void* user,CPUState* cpu,u32 address,u32* canonical,u32* bias) {
    assert(user==&guest && cpu==&guest);++resolutions;
    if(!accept || address!=0x80A00100u)return false;
    *canonical=0xC0400100u;*bias=address-*canonical;return true;
}
'''
DISPATCH_MAIN='''
static void reset(u32 pc) {
    lookups=resolutions=native_runs=original_runs=slow_runs=events=0;
    replacement=host=extra=false;accept=true;guest.pc=pc;expected_pc=pc;
    gcn_rel_operands_enabled=true;gcn_native_rel_bias=0x55u;
}
int main(void) {
    gcn_rel_resolver=resolve;gcn_rel_resolver_user=&guest;
    assert(gcnllr_has_fixed_mem1_code(0x80003100u));
    assert(gcnllr_has_fixed_mem1_code(0x8000310Cu));
    assert(!gcnllr_has_fixed_mem1_code(0x80003110u));
    assert(!gcnllr_has_fixed_mem1_code(0x80004FFCu));
    assert(gcnllr_has_fixed_mem1_code(0x80005000u));
    assert(!gcnllr_has_fixed_mem1_code(0x80005008u));
    reset(0x80003100u);
    assert(selected_dispatch(&guest,guest.pc));
    assert(lookups==1 && resolutions==0 && original_runs==1 && events==12);
    reset(0x80003100u);replacement=true;host=true;
    assert(selected_dispatch(&guest,guest.pc));
    assert(lookups==0 && resolutions==0 && original_runs==0 && events==1);
    reset(0x80003100u);host=true;
    assert(selected_dispatch(&guest,guest.pc));
    assert(lookups==0 && resolutions==0 && original_runs==0 && events==12);
    // Verified live dispatch needs one canonical lookup and no failed search
    // for its actual PC; preserve the existing live-REL/replacement priority.
    reset(0x80A00100u);replacement=host=true;
    assert(selected_dispatch(&guest,guest.pc));
    assert(lookups==1 && resolutions==1 && native_runs==1 && events==0);
    assert(gcn_native_rel_bias==0x55u && guest.pc==0x80A00100u);
    // Rejection or missing prepared operands never enters a native REL body.
    reset(0x80A00100u);accept=false;
    assert(!selected_dispatch(&guest,guest.pc));
    assert(lookups==1 && resolutions==1 && native_runs==0 && slow_runs==1);
    reset(0x80A00100u);gcn_rel_operands_enabled=false;
    assert(!selected_dispatch(&guest,guest.pc));
    assert(lookups==0 && resolutions==1 && native_runs==0);
    // No cross-body approval is cached: the same PC must be resolved anew.
    reset(0x80A00100u);assert(selected_dispatch(&guest,guest.pc));accept=false;
    assert(!selected_dispatch(&guest,guest.pc));
    assert(resolutions==2 && native_runs==1 && gcn_native_rel_bias==0x55u);
    // An enabled fixed mod extra keeps original priority over live binding.
    reset(0x80A00100u);extra=true;
    assert(selected_dispatch(&guest,guest.pc));
    assert(resolutions==0 && lookups==1 && original_runs==1 && native_runs==0);
    // Exact ends/gaps stay eligible for resolution; malformed/non-MEM1 PCs
    // keep the donor fallback, without asking a resolver that cannot admit them.
    reset(0x80003110u);assert(!selected_dispatch(&guest,guest.pc));
    assert(resolutions==1 && native_runs==0);
    const u32 invalid[]={0x80A00101u,0x00003100u,0x81800000u,0xC0A00100u};
    for(unsigned i=0;i<sizeof(invalid)/sizeof(invalid[0]);i++) {
        reset(invalid[i]);assert(!selected_dispatch(&guest,guest.pc));
        assert(resolutions==0 && lookups==1 && slow_runs==1);
    }
    reset(0x80A00100u);gcn_rel_resolver=NULL;
    assert(!selected_dispatch(&guest,guest.pc));assert(resolutions==0 && lookups==1);
    return 0;
}
'''


class NativeRelDispatch(unittest.TestCase):
    def test_fixed_ranges_are_exact_and_validated(self):
        self.assertEqual(fixed_mem1_ranges(DISPATCH_TABLES),[(0x80003100,0x80003110),(0x80005000,0x80005008)])
        for tables in ('',DISPATCH_TABLES.replace('0x80003108u, 0x80003110u','0x80003104u, 0x80003110u'),
                       DISPATCH_TABLES.replace('0x80005008u','0x80005007u'),
                       DISPATCH_TABLES.replace('0x80005008u','0x80005000u'),
                       DISPATCH_TABLES.replace('0x80005008u','0x81800004u'),
                       DISPATCH_TABLES.replace('0x80005008u','bogus')):
            with self.subTest(tables=tables):
                with self.assertRaises(ValueError):fixed_mem1_ranges(tables)

    def test_compiled_dispatch_order_and_live_verification(self):
        core=os.environ.get('GCNLLR_RECOMPCORE')
        compiler=os.environ.get('CC') or shutil.which('gcc') or shutil.which('cc')
        if not core or not compiler:self.skipTest('Set GCNLLR_RECOMPCORE and CC for compiled native dispatch')
        repo=Path(__file__).resolve().parents[1]
        donor=(repo/'third_party/bluewake/cmake/composite/module_export.c').read_text()
        selected=re.search(r'static int selected_dispatch\(CPUState\* ctx, u32 address\)\n\{.*?\n\}',donor,re.S)
        self.assertIsNotNone(selected)
        source=DISPATCH_FIXTURE+adapt_module_export(selected[0],DISPATCH_TABLES)+DISPATCH_MAIN
        with tempfile.TemporaryDirectory(prefix='gcnllr-rel-dispatch-') as directory:
            root=Path(directory);path=root/'test.c';path.write_text(source)
            executable=root/('test.exe' if os.name=='nt' else 'test')
            run_checked([compiler,'-std=gnu11','-O2','-I'+str(Path(core)/'GXRuntime/include'),
                         '-I'+str(repo/'include'),str(path),'-o',str(executable)],timeout=60)
            run_checked([str(executable)],timeout=30)


class NativeRelOperands(unittest.TestCase):
    def test_compiled_actual_addresses_and_signed_operands(self):
        core=os.environ.get('GCNLLR_RECOMPCORE')
        compiler=os.environ.get('CC') or shutil.which('gcc') or shutil.which('cc')
        if not core or not compiler:self.skipTest('Set GCNLLR_RECOMPCORE and CC for compiled native operands')
        code=b''.join(v.to_bytes(4,'big') for v in (0x3C600000,0x38630000,0x90640000,0x48000001))
        for extracted,bound in ((False,False),(True,False),(False,True),(True,True)):
            with self.subTest(extracted_loop=extracted,bound_operands=bound):
                original=SOURCE
                if extracted:
                    original=original.replace('void func_C0400100(CPUState* ctx_param)',
                        'static void loop_C0400100(CPUState* ctx_param)')
                    original+='\nvoid func_C0400100(CPUState* ctx_param) {loop_C0400100(ctx_param);}\n'
                body,_=adapt(original,0xC0400100,code,{0:6,4:4,8:4,12:10},
                             operand_offsets=(0,4,8,12) if bound else None)
                with tempfile.TemporaryDirectory(prefix='gcnllr-rel-contract-') as directory:
                    root=Path(directory);(root/'gcnllr_relocated.h').write_text(RELOCATED_HEADER)
                    source=root/'test.c'
                    executable=root/('test.exe' if os.name=='nt' else 'test')
                    for fixed in (False,True):
                        with self.subTest(fixed_mem1=fixed):
                            main=MAIN
                            prefix=''
                            globals=''
                            defines=[]
                            if bound:
                                globals='\nu32 gcn_rel_operands_C0400100[4];\n'
                                main=main.replace('        guest.pc=actual;guest.gpr[4]=data+4;',
                                    '        for(unsigned q=0;q<4;q++)gcn_rel_operands_C0400100[q]=read_be32(guest.ram+p+q*4);\n'
                                    '        guest.pc=actual;guest.gpr[4]=data+4;')
                            if fixed:
                                prefix='unsigned char contract_mem1[0x01800000];\n'
                                main=main.replace('guest.ram=calloc(1,0x01800000);','guest.ram=contract_mem1;')
                                main=main.replace('free(guest.ram);','')
                                defines=['-DBW_GUEST_MEM1=contract_mem1','-DBW_GUEST_MEM1_SIZE=0x01800000u']
                            source.write_text(prefix+body+globals+DIRECT+REL_CALL_HELPER+main)
                            run_checked([compiler,'-std=gnu11','-O2',*defines,'-I'+str(Path(core)/'GXRuntime/include'),
                                '-I'+str(Path(__file__).resolve().parents[1]/'third_party/bluewake/cmake/composite'),
                                str(source),'-o',str(executable)],timeout=60)
                            run_checked([str(executable)],timeout=30)

        # Actual generated local-label continuation plus DOL and live-REL
        # native callees; exercise ready/deopt/exception/budget behavior.
        original=SOURCE.replace('    }\n}\n#undef ctx', '''
label_C0400110:
    ctx->gpr[5]++;
    ctx->pc=0xC0400114u;
    return;
    }
}
#undef ctx''')
        code+=b'\x60\x00\x00\x00'*2
        body,_=adapt(original,0xC0400100,code,{0:6,4:4,8:4,12:10})
        main=MAIN.replace('    free(guest.ram);','    continuation_contract();\n    free(guest.ram);')
        with tempfile.TemporaryDirectory(prefix='gcnllr-rel-call-contract-') as directory:
            root=Path(directory);(root/'gcnllr_relocated.h').write_text(RELOCATED_HEADER)
            source=root/'test.c';source.write_text(body+DIRECT+REL_CALL_HELPER+CONTINUATION+main)
            executable=root/('test.exe' if os.name=='nt' else 'test')
            run_checked([compiler,'-std=gnu11','-O2','-I'+str(Path(core)/'GXRuntime/include'),
                '-I'+str(Path(__file__).resolve().parents[1]/'third_party/bluewake/cmake/composite'),
                str(source),'-o',str(executable)],timeout=60)
            run_checked([str(executable)],timeout=30)

if __name__=='__main__':unittest.main()
