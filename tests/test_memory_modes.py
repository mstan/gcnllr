# SPDX-License-Identifier: MIT
"""Compile guarded/eager module contracts and their actual memory overlays."""
import importlib.util,os,re,shutil,subprocess,sys,tempfile,unittest
from pathlib import Path
ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools'))
from native_memory_ownership import prepare
spec=importlib.util.spec_from_file_location('baseline_memory_fixture',ROOT/'tests/test_memory_access.py')
baseline=importlib.util.module_from_spec(spec);spec.loader.exec_module(baseline)

EAGER_MAIN=r'''
int main(void) {
    for(unsigned width=1;width<=8;width*=2)for(unsigned generated=0;generated<2;++generated) {
        reset();assert(gcnllr_module_memory_mode_v1()==GCN_NATIVE_MEMORY_MODE_EAGER);
        const u32 at=width==1 ? 4096u:4095u;mark(at,width);
        bool ool=false;expected_pc=0x80005000;expected_suffix=19;
        u64 got=generated ? generated_read(width,GC_RAM_BASE+at,&ool):raw_read(&cpu,GC_RAM_BASE+at,width);
        assert(got==repeated(0x11,width) && !ool && !preparations);
        assert(cpu.pc==0x1234 && cpu.cycle_observation_suffix==99 && cpu.downcount==-17);
        cpu.reserve_valid=true;cpu.reserve_addr=GC_RAM_BASE+at;
        g_mem_write_journal=journal;g_mem_write_journal_user=&cpu;
        if(generated)generated_write(width,GC_RAM_BASE+at,UINT64_C(0x1020304050607080),&ool);
        else raw_write(&cpu,GC_RAM_BASE+at,width,UINT64_C(0x1020304050607080));
        /* A journal/reservation still needs the original out-of-line write,
         * even when ownership is eager. It publishes CIA/suffix as before. */
        assert(ool==(generated!=0) && !preparations && journals==1 && journal_before==0x11 && !cpu.reserve_valid);
        assert(cpu.pc==(generated ? expected_pc:0x1234u));
        assert(cpu.cycle_observation_suffix==(generated ? expected_suffix:99u) && cpu.downcount==-17);
        assert(raw_read(&cpu,GC_RAM_BASE+at,width)==(UINT64_C(0x1020304050607080)&repeated(0xff,width)));
    }
    reset();mark(4095,8);
    assert(raw_read(&cpu,0xc0000000u+4095,4)==0x11111111u && !preparations);
    alias_pointer=ram+4095;alias_length=8;
    assert(raw_read(&cpu,0x70000000u,8)==repeated(0x11,8));
    raw_write(&cpu,0x70000000u,2,0xabcd);assert(read_be16(ram+4095)==0xabcd && !preparations);
    reset();memset(foreign,0x66,sizeof foreign);alias_pointer=foreign;alias_length=sizeof foreign;
    assert(raw_read(&cpu,0x70000000u,4)==0x66666666u);
    raw_write(&cpu,0x70000000u,2,0x7788);assert(read_be16(foreign)==0x7788 && !preparations);
    reset();bool ool=false;expected_pc=0x80006000;expected_suffix=23;
    assert(generated_read(4,0xcc001000u,&ool)==0x55 && ool && external_reads==1);
    assert(cpu.pc==expected_pc && cpu.cycle_observation_suffix==expected_suffix && !preparations);
    ool=false;generated_write(4,0xcc001000u,0x12345678,&ool);
    assert(ool && external_writes==1 && !preparations);
    reset();mark(4096,4);u32 offset=0;
    assert(get_ram_ptr(&cpu,GC_RAM_BASE+4096,4,&offset)==ram+4096 && offset==4096);
    assert(ppc_dispatch_poll_read_stable(&cpu,GC_RAM_BASE+4096,4));
    cpu.gpr[11]=GC_RAM_BASE+4100;assert(bw_inline_gpr_memory_ready(&cpu,31));
    g_ppc_guest_aliases_overlap_mem1=true;
    assert(!ppc_dispatch_poll_read_stable(&cpu,GC_RAM_BASE+4096,4));
    g_ppc_guest_aliases_overlap_mem1=false;
    assert(!ppc_dispatch_poll_read_stable(&cpu,0xc0001000u,4));
    assert(!gcn_native_memory_prepare_pointer(ram,cpu.ram_size,NULL,4,false));
    assert(!gcn_native_memory_prepare_pointer(ram,cpu.ram_size,(void*)UINTPTR_MAX,4,false));
    assert(gcn_native_memory_pending_range(GCN_NATIVE_MEMORY_BYTES-1,2));
    assert(!gcn_native_memory_prepare_offset(GCN_NATIVE_MEMORY_BYTES-1,2,false));
    assert(gcnllr_module_memory_v1(prepare_memory,&cpu)==NULL);
    assert(gcnllr_module_memory_v1(NULL,NULL)==NULL && !preparations);
    puts("Eager CPU memory contracts passed; resident binding rejected; no ownership callback");return 0;
}
'''

def eager_fixture():
    fixture=baseline.FIXTURE
    old='''    assert(found==gcnllr_memory_pages);pages=found;'''
    assert fixture.count(old)==1
    fixture=fixture.replace(old,'''    assert(found==NULL);static u8 rejected_pages[GCN_NATIVE_MEMORY_PAGE_COUNT];pages=rejected_pages;''')
    # The scratch flags deliberately never bind to the eager module: dirtying
    # them tests that no ownership array is exposed or consulted.
    return fixture[:fixture.rindex('int main(void) {')]+EAGER_MAIN

PROBE=r'''
#include "core/cpu.h"
u32 probe_raw_read(CPUState* cpu,u32 a) {return mem_read32(cpu,a);}
void probe_raw_write(CPUState* cpu,u32 a,u32 v) {mem_write32(cpu,a,v);}
#include "gather_pipe.h"
u32 probe_generated_read(CPUState* cpu,u32 a,bool* ool) {return bw_read32_ato(ool,cpu,0x80001000,7,a);}
void probe_generated_write(CPUState* cpu,u32 a,u32 v,bool* ool) {bw_write32_ato(ool,cpu,0x80001000,7,a,v);}
'''

class CompiledMemoryModes(unittest.TestCase):
    def test_actual_overlays_accesses_binding_and_codegen(self):
        core=os.environ.get('GCNLLR_RECOMPCORE');cc=os.environ.get('CC') or shutil.which('gcc') or shutil.which('cc')
        if not core or not cc:self.skipTest('Set GCNLLR_RECOMPCORE and CC for compiled memory contracts')
        with tempfile.TemporaryDirectory(prefix='memory-mode-fixture-') as directory:
            out=Path(directory);overlay=prepare(Path(core)/'GXRuntime/include/core/cpu.h',ROOT/'third_party/bluewake/cmake/composite',out/'overlay')
            for fixed,eager in ((False,False),(True,False),(True,True)):
                label=('module' if fixed else 'host')+('-eager' if eager else '-guarded')
                with self.subTest(mode=label):
                    text=eager_fixture() if eager else baseline.FIXTURE
                    if fixed and not eager:
                        text=text.replace('int main(void) {','int main(void) {\n    assert(gcnllr_module_memory_mode_v1()==GCN_NATIVE_MEMORY_MODE_GUARDED);')
                    source=out/(label+'.c');source.write_text(text)
                    defines=['-DGCNLLR_MEMORY_EAGER='+str(int(eager))] if fixed else []
                    if fixed:defines+=['-DGCNLLR_MEMORY_FIXED=1','-DBW_GUEST_MEM1=bw_guest_mem1','-DBW_GUEST_MEM1_SIZE=0x02000000u']
                    includes=['-I'+str(ROOT/'include'),'-I'+overlay['include'],'-I'+str(ROOT/'include'),
                       '-I'+str(Path(core)/'GXRuntime/include'),'-I'+str(ROOT/'third_party/bluewake/cmake/composite')]
                    executable=out/(label+'.exe')
                    command=[cc,'-std=c11','-O2','-Wall','-Wextra','-Werror','-Wno-unused-function',*defines,*includes,
                             str(source),str(ROOT/'src/recompcore/memory_access.c'),'-o',str(executable)]
                    built=subprocess.run(command,capture_output=True,text=True,timeout=60)
                    self.assertEqual(built.returncode,0,built.stdout+built.stderr)
                    run=subprocess.run([str(executable)],capture_output=True,text=True,timeout=30)
                    self.assertEqual(run.returncode,0,run.stdout+run.stderr)
                    if eager:self.assertIn('resident binding rejected',run.stdout)
                    # Probe separately so manual generic API tests cannot add
                    # deliberate cold helper calls to the inspected assembly.
                    probe=out/(label+'-probe.c');probe.write_text(PROBE)
                    assembly=out/(label+'.s')
                    result=subprocess.run([cc,'-std=c11','-O2',*defines,*includes,'-S',str(probe),'-o',str(assembly)],capture_output=True,text=True,timeout=60)
                    self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                    text=assembly.read_text()
                    if eager:
                        self.assertNotIn('gcn_native_memory_prepare_offset',text)
                        self.assertNotIn('gcnllr_memory_pages',text)
                    else:self.assertIn('gcn_native_memory_prepare_offset',text)
            # Guard-free policy cannot silently be selected for the host API.
            invalid=subprocess.run([cc,'-std=c11','-DGCNLLR_MEMORY_EAGER=1','-I'+str(ROOT/'include'),
                '-fsyntax-only',str(ROOT/'src/recompcore/memory_access.c')],capture_output=True,text=True,timeout=60)
            self.assertNotEqual(invalid.returncode,0)
            self.assertIn('fixed CPU module build policy',invalid.stderr)

if __name__=='__main__':unittest.main(verbosity=2)
