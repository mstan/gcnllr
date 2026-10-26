# SPDX-License-Identifier: MIT
"""Compile actual pinned header overlays against portable memory barriers."""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from native_memory_ownership import adapt_cpu,adapt_gather,adapt_gpr,function,prepare

ROOT=Path(__file__).resolve().parents[1]
COMPOSITE=ROOT/'third_party/bluewake/cmake/composite'

FIXTURE=r'''
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "core/cpu.h"
/* Capture the ordinary CPU helpers before gather_pipe's macro aliases. */
static u64 raw_read(CPUState* c,u32 a,unsigned n) {
    switch(n) {case 1:return mem_read8(c,a);case 2:return mem_read16(c,a);
        case 4:return mem_read32(c,a);default:return mem_read64(c,a);}
}
static void raw_write(CPUState* c,u32 a,unsigned n,u64 v) {
    switch(n) {case 1:mem_write8(c,a,(u8)v);break;case 2:mem_write16(c,a,(u16)v);break;
        case 4:mem_write32(c,a,(u32)v);break;default:mem_write64(c,a,v);break;}
}
#include "gather_pipe.h"
#include "inline_gpr.h"
#if defined(GCNLLR_MEMORY_FIXED) && GCNLLR_MEMORY_FIXED
u8 bw_guest_mem1[GCN_NATIVE_MEMORY_BYTES];
#else
static u8 arena[24576];
static u8 host_pages[GCN_NATIVE_MEMORY_PAGE_COUNT];
#endif
static CPUState cpu;
static u8* ram;
static u8* pages;
static u8 foreign[32];
static u8* alias_pointer;
static u32 alias_length,alias_offset;
static unsigned preparations,terminal_failures,journals,external_reads,external_writes;
static bool reject,check_timing,expect_write;
static u32 seen_offset,seen_size,expected_pc,expected_suffix;
static u8 journal_before;
PPCMemWriteJournal g_mem_write_journal;
void* g_mem_write_journal_user;
bool g_ppc_guest_aliases_overlap_mem1;
BwGatherPipeWrite bw_gather_pipe_write;
BwGatherPipeBytes bw_gather_pipe_bytes;
u8 bw_gather_pipe_buffer[BW_GATHER_PIPE_BATCH+8u];
u32 bw_gather_pipe_length;
void bw_gather_pipe_flush(void) {bw_gather_pipe_length=0;}
bool ppc_guest_alias_resolve(u32 a,u32 n,u8** p,u32* o) {
    if(alias_pointer && a>=0x70000000u && a-0x70000000u<alias_length &&
       n<=alias_length-(a-0x70000000u)) {
        *p=alias_pointer+(a-0x70000000u);*o=alias_offset;return true;
    }
    return false;
}
static u64 external_read(CPUState* c,u32 a,u8 n) {
    (void)c;(void)a;(void)n;++external_reads;return 0x55;
}
static void external_write(CPUState* c,u32 a,u64 v,u8 n) {
    (void)c;(void)a;(void)v;(void)n;++external_writes;
}
static bool prepare_memory(void* user,u32 offset,u32 size,bool writing) {
    assert(user==&cpu && offset<cpu.ram_size && size<=cpu.ram_size-offset);
    ++preparations;seen_offset=offset;seen_size=size;assert(writing==expect_write);
    if(check_timing)assert(cpu.pc==expected_pc && cpu.cycle_observation_suffix==expected_suffix);
    /* Preparation must precede reservation invalidation and journal delivery. */
    if(writing && g_mem_write_journal)assert(cpu.reserve_valid && journals==0);
    if(reject) {++terminal_failures;return false;}
    memset(ram+offset,0xA5,size);
    for(u32 p=offset>>12;p<=(offset+size-1)>>12;p++)pages[p]=0;
    return true;
}
static void bind_memory(GcnNativeMemoryPrepare fn) {
#if defined(GCNLLR_MEMORY_FIXED) && GCNLLR_MEMORY_FIXED
    u8* found=gcnllr_module_memory_v1(fn,&cpu);
    assert(found==gcnllr_memory_pages);pages=found;
#else
    pages=host_pages;gcn_native_memory_bind(pages,fn,&cpu);
    assert(gcnllr_memory_pages==pages);
#endif
}
static void journal(u32 offset,u32 size,void* user) {
    assert(user==&cpu && size && offset<cpu.ram_size && !cpu.reserve_valid);
    journal_before=ram[offset];++journals;
}
static void reset(void) {
    memset(&cpu,0,sizeof(cpu));
#if defined(GCNLLR_MEMORY_FIXED) && GCNLLR_MEMORY_FIXED
    ram=bw_guest_mem1;
#else
    ram=arena+4096;
#endif
    cpu.ram=ram;cpu.ram_size=16384;cpu.external_read=external_read;cpu.external_write=external_write;
    bind_memory(prepare_memory);memset(pages,0,GCN_NATIVE_MEMORY_PAGE_COUNT);memset(ram,0x11,cpu.ram_size);
    preparations=terminal_failures=journals=external_reads=external_writes=0;
    reject=check_timing=expect_write=false;alias_pointer=NULL;alias_length=0;alias_offset=(u32)-1;
    g_mem_write_journal=NULL;g_mem_write_journal_user=NULL;
    cpu.pc=0x1234u;cpu.cycle_observation_suffix=99;cpu.downcount=-17;
}
static u64 repeated(u8 byte,unsigned width) {
    u64 result=0;for(unsigned i=0;i<width;i++)result=(result<<8)|byte;return result;
}
static void mark(u32 offset,u32 size) {
    for(u32 p=offset>>12;p<=(offset+size-1)>>12;p++)pages[p]=1;
}
static u64 generated_read(unsigned width,u32 address,bool* ool) {
    switch(width) {case 1:return bw_read8_ato(ool,&cpu,expected_pc,expected_suffix,address);
        case 2:return bw_read16_ato(ool,&cpu,expected_pc,expected_suffix,address);
        case 4:return bw_read32_ato(ool,&cpu,expected_pc,expected_suffix,address);
        default:return bw_read64_ato(ool,&cpu,expected_pc,expected_suffix,address);}
}
static void generated_write(unsigned width,u32 address,u64 value,bool* ool) {
    switch(width) {case 1:bw_write8_ato(ool,&cpu,expected_pc,expected_suffix,address,(u8)value);break;
        case 2:bw_write16_ato(ool,&cpu,expected_pc,expected_suffix,address,(u16)value);break;
        case 4:bw_write32_ato(ool,&cpu,expected_pc,expected_suffix,address,(u32)value);break;
        default:bw_write64_ato(ool,&cpu,expected_pc,expected_suffix,address,value);break;}
}
static void accesses(void) {
    for(unsigned width=1;width<=8;width*=2)for(unsigned generated=0;generated<2;generated++) {
        reset();const u32 offset=width==1 ? 4096u:4095u;
        pages[1]=1; /* Only the second page is pending for cross-page reads. */
        expected_pc=0x80005000u+width;expected_suffix=23;check_timing=generated!=0;
        bool ool=false;
        const u64 got=generated ? generated_read(width,GC_RAM_BASE+offset,&ool):raw_read(&cpu,GC_RAM_BASE+offset,width);
        assert(got==repeated(0xA5,width) && preparations==1 && seen_offset==offset && seen_size==width);
        assert(ool==(generated!=0) && cpu.downcount==-17);
        reset();pages[1]=1;expect_write=true;
        expected_pc=0x80006000u+width;expected_suffix=29;check_timing=generated!=0;
        cpu.reserve_valid=true;cpu.reserve_addr=GC_RAM_BASE+offset;
        g_mem_write_journal=journal;g_mem_write_journal_user=&cpu;
        ool=false;const u64 value=UINT64_C(0x1020304050607080);
        if(generated)generated_write(width,GC_RAM_BASE+offset,value,&ool);
        else raw_write(&cpu,GC_RAM_BASE+offset,width,value);
        assert(preparations==1 && journals==1 && journal_before==0xA5 && !cpu.reserve_valid);
        assert(raw_read(&cpu,GC_RAM_BASE+offset,width)==(value & repeated(0xFF,width)));
        assert(ool==(generated!=0) && cpu.downcount==-17);
    }
}
static void pure_readiness_and_fast_path(void) {
    reset();mark(4096,8);u32 offset=0;
    assert(get_ram_ptr(&cpu,GC_RAM_BASE+4096,8,&offset)==ram+4096 && offset==4096);
    assert(!preparations && pages[1]);
    assert(!ppc_dispatch_poll_read_stable(&cpu,GC_RAM_BASE+4096,8));
    cpu.gpr[11]=GC_RAM_BASE+4100;
    assert(!bw_inline_gpr_memory_ready(&cpu,31));assert(!preparations && pages[1]);
    pages[1]=0;
    assert(ppc_dispatch_poll_read_stable(&cpu,GC_RAM_BASE+4096,8));
    assert(bw_inline_gpr_memory_ready(&cpu,31) && !preparations);
    expected_pc=0x80007000;expected_suffix=51;bool ool=false;
    assert(generated_read(4,GC_RAM_BASE+4096,&ool)==0x11111111u);
    assert(!ool && !preparations && cpu.pc==0x1234 && cpu.cycle_observation_suffix==99);
    generated_write(4,GC_RAM_BASE+4096,0x12345678u,&ool);
    assert(!ool && !preparations && cpu.pc==0x1234 && cpu.cycle_observation_suffix==99);
    mark(4096,4);expect_write=false;check_timing=true;
    assert(bw_read32_at(&cpu,expected_pc,expected_suffix,GC_RAM_BASE+4096)==0xA5A5A5A5u);
    mark(4096,4);expect_write=true;
    bw_write32_at(&cpu,expected_pc,expected_suffix,GC_RAM_BASE+4096,0x76543210u);
    assert(raw_read(&cpu,GC_RAM_BASE+4096,4)==0x76543210u && preparations==2);
}
static void aliases_and_pointer_membership(void) {
    reset();mark(4095,4);
    assert(raw_read(&cpu,0xC0000000u+4095,4)==0xA5A5A5A5u && preparations==1);
    reset();alias_pointer=ram+4095;alias_length=8;mark(4095,8);
    assert(raw_read(&cpu,0x70000000u,8)==repeated(0xA5,8));
    assert(preparations==1 && seen_offset==4095 && seen_size==8);
    mark(4095,2);expect_write=true;raw_write(&cpu,0x70000000u,2,0xABCD);
    assert(read_be16(ram+4095)==0xABCD && preparations==2);
    /* A registered alias backed by other storage must never observe/prepare
     * unrelated MEM1, even if a correspondingly numbered page is pending. */
    reset();memset(foreign,0x66,sizeof(foreign));alias_pointer=foreign;alias_length=sizeof(foreign);
    mark(0,1);assert(raw_read(&cpu,0x70000000u,4)==0x66666666u && !preparations);
    expect_write=true;raw_write(&cpu,0x70000000u,2,0x7788);
    assert(read_be16(foreign)==0x7788 && !preparations && pages[0]);
    /* General sized pointer queries preserve only the MEM1 intersection. */
    reset();mark(cpu.ram_size-1,1);
    assert(gcn_native_memory_prepare_pointer(ram,cpu.ram_size,ram+cpu.ram_size-1,8,false));
    assert(preparations==1 && seen_offset==cpu.ram_size-1 && seen_size==1);
    reset();mark(0,1);
    assert(gcn_native_memory_prepare_pointer(ram,cpu.ram_size,(void*)((uintptr_t)ram-1),2,false));
    assert(preparations==1 && seen_offset==0 && seen_size==1);
    assert(!gcn_native_memory_prepare_pointer(ram,cpu.ram_size,(void*)UINTPTR_MAX,4,false));
    assert(gcn_native_memory_pending_range(GCN_NATIVE_MEMORY_BYTES-1,2));
    assert(!gcn_native_memory_prepare_offset(GCN_NATIVE_MEMORY_BYTES-1,2,false));
}
static void failure_and_eager(void) {
    for(unsigned width=1;width<=8;width*=2)for(unsigned generated=0;generated<2;generated++) {
        reset();mark(4096,width);reject=true;bool ool=false;
        expected_pc=0x80008000u;expected_suffix=7;check_timing=generated!=0;
        assert((generated ? generated_read(width,GC_RAM_BASE+4096,&ool):raw_read(&cpu,GC_RAM_BASE+4096,width))==0);
        assert(terminal_failures==1 && preparations==1 && pages[1] && ram[4096]==0x11 && !external_reads);
        expect_write=true;cpu.reserve_valid=true;cpu.reserve_addr=GC_RAM_BASE+4096;
        g_mem_write_journal=journal;g_mem_write_journal_user=&cpu;
        if(generated)generated_write(width,GC_RAM_BASE+4096,0,&ool);else raw_write(&cpu,GC_RAM_BASE+4096,width,0);
        assert(terminal_failures==2 && !journals && cpu.reserve_valid && ram[4096]==0x11 && !external_writes);
    }
    reset();mark(4096,4);bind_memory(NULL);
    assert(raw_read(&cpu,GC_RAM_BASE+4096,4)==0 && !preparations && pages[1]);
    raw_write(&cpu,GC_RAM_BASE+4096,4,0);assert(ram[4096]==0x11 && pages[1]);
    memset(pages,0,GCN_NATIVE_MEMORY_PAGE_COUNT);
    assert(raw_read(&cpu,GC_RAM_BASE+4096,4)==0x11111111u);
#if !defined(GCNLLR_MEMORY_FIXED) || !GCNLLR_MEMORY_FIXED
    gcn_native_memory_bind(NULL,NULL,NULL);
    assert(!gcn_native_memory_pending_range(0,8192));
    assert(raw_read(&cpu,GC_RAM_BASE+4096,4)==0x11111111u);
#endif
    assert(raw_read(&cpu,0xCC001000u,4)==0x55 && external_reads==1);
    raw_write(&cpu,0xCC001000u,4,0);assert(external_writes==1);
}
static bool reference_pending(u32 offset,u32 size) {
    if(offset>GCN_NATIVE_MEMORY_BYTES || size>GCN_NATIVE_MEMORY_BYTES-offset)return true;
    if(!size)return false;
    for(u32 page=offset>>12;page<=((offset+size-1)>>12);page++)if(pages[page])return true;
    return false;
}
static void predicate_boundaries(void) {
    const u32 offsets[]={0,4093,4095,4096,8191,24u*1024u*1024u-8u,
        24u*1024u*1024u-1u,24u*1024u*1024u,GCN_NATIVE_MEMORY_BYTES-4096,
        GCN_NATIVE_MEMORY_BYTES-8,GCN_NATIVE_MEMORY_BYTES-1,GCN_NATIVE_MEMORY_BYTES,
        GCN_NATIVE_MEMORY_BYTES+1u,UINT32_MAX};
    const u32 sizes[]={0,1,2,4,8,4095,4096,4097,8193,24u*1024u*1024u,
        GCN_NATIVE_MEMORY_BYTES,GCN_NATIVE_MEMORY_BYTES+1u,UINT32_MAX};
    reset();
    for(unsigned pattern=0;pattern<4;pattern++) {
        memset(pages,0,GCN_NATIVE_MEMORY_PAGE_COUNT);
        pages[0]=pattern&1;pages[1]=(pattern>>1)&1;
        pages[GCN_NATIVE_MEMORY_PAGE_COUNT-1]=pattern&1;
        for(unsigned i=0;i<sizeof(offsets)/sizeof(offsets[0]);i++)
            for(unsigned j=0;j<sizeof(sizes)/sizeof(sizes[0]);j++)
                assert(gcn_native_memory_pending_range(offsets[i],sizes[j])==reference_pending(offsets[i],sizes[j]));
    }
    u32 random=0x7684e9b1u;
    for(u32 i=0;i<8192u;i++) {
        random=random*1664525u+1013904223u;
        const u32 offset=random%(GCN_NATIVE_MEMORY_BYTES+17u);
        random=random*1664525u+1013904223u;
        const u32 size=(i&7u)==0u ? random:random%8195u;
        pages[(random>>12)%GCN_NATIVE_MEMORY_PAGE_COUNT]=(random&1u)?0x80u:0u;
        assert(gcn_native_memory_pending_range(offset,size)==reference_pending(offset,size));
    }
}
int main(void) {
    predicate_boundaries();
    accesses();pure_readiness_and_fast_path();aliases_and_pointer_membership();failure_and_eager();
    puts("memory barriers: 8/16/32/64, aliases/cross-page, journals/reservations, pure readiness, CIA/suffix and failure/eager paths passed");
    return 0;
}
'''

class MemoryAccess(unittest.TestCase):
    def core(self):
        core=os.environ.get('GCNLLR_RECOMPCORE')
        if not core:self.skipTest('Set GCNLLR_RECOMPCORE for pinned ownership overlay checks')
        return Path(core)

    def test_overlay_identity_pure_resolver_and_unknown_shapes(self):
        core=self.core();cpu=core/'GXRuntime/include/core/cpu.h'
        paths=[cpu,COMPOSITE/'gather_pipe.h',COMPOSITE/'inline_gpr.h']
        originals=[p.read_bytes() for p in paths]
        with tempfile.TemporaryDirectory(prefix='gcnllr-memory-overlay-') as directory:
            root=Path(directory);receipt=prepare(cpu,COMPOSITE,root)
            transformed=Path(receipt['cpu_header']).read_text()
            self.assertEqual(function(transformed,'get_ram_ptr'),function(cpu.read_text(),'get_ram_ptr'))
            self.assertEqual([p.read_bytes() for p in paths],originals)
            for info in receipt['outputs'].values():
                self.assertEqual(hashlib.sha256(Path(info['path']).read_bytes()).hexdigest(),info['sha256'])
            times={p:Path(p).stat().st_mtime_ns for p in [r['path'] for r in receipt['outputs'].values()]}
            self.assertEqual(prepare(cpu,COMPOSITE,root),receipt)
            self.assertEqual(times,{p:Path(p).stat().st_mtime_ns for p in times})
            self.assertEqual(json.loads(Path(receipt['manifest']).read_text()),receipt)
            changed=root/'changed.h';changed.write_bytes(originals[0]+b'\n')
            with self.assertRaises(ValueError):prepare(changed,COMPOSITE,root/'rejected')
            self.assertFalse((root/'rejected').exists())
        for transform,original in zip((adapt_cpu,adapt_gather,adapt_gpr),originals):
            with self.assertRaises(ValueError):transform(original.decode().replace('get_ram_ptr','changed_pointer')
                if transform==adapt_cpu else original.decode().replace('BW_RAM_SIZE(cpu) - (size)','changed_size')
                if transform==adapt_gather else original.decode().replace('get_ram_ptr','changed_pointer'))

    def test_compiled_accesses(self):
        core=self.core();compiler=os.environ.get('CC') or shutil.which('gcc') or shutil.which('cc')
        if not compiler:self.skipTest('Set CC for compiled memory access fixtures')
        with tempfile.TemporaryDirectory(prefix='gcnllr-memory-access-') as directory:
            root=Path(directory);receipt=prepare(core/'GXRuntime/include/core/cpu.h',COMPOSITE,root/'overlay')
            source=root/'fixture.c';source.write_text(FIXTURE)
            for fixed in (False,True):
                with self.subTest(fixed_mem1=fixed):
                    executable=root/('fixed.exe' if fixed else 'host.exe')
                    defines=['-DGCNLLR_MEMORY_FIXED=1','-DBW_GUEST_MEM1=bw_guest_mem1',
                             '-DBW_GUEST_MEM1_SIZE=0x02000000u'] if fixed else []
                    command=[compiler,'-std=c11','-O2','-Wall','-Wextra','-Werror',*defines,
                             '-I'+receipt['include'],'-I'+str(ROOT/'include'),
                             '-I'+str(core/'GXRuntime/include'),'-I'+str(COMPOSITE),
                             str(source),str(ROOT/'src/recompcore/memory_access.c'),'-o',str(executable)]
                    built=subprocess.run(command,capture_output=True,text=True,timeout=60)
                    self.assertEqual(built.returncode,0,built.stdout+built.stderr)
                    result=subprocess.run([str(executable)],capture_output=True,text=True,timeout=30)
                    self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                    self.assertIn('failure/eager paths passed',result.stdout)

if __name__=='__main__':unittest.main()
