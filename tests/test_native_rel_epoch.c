/* SPDX-License-Identifier: MIT */
#include "gcnllr/native_rel.h"
#include "gcnllr/native_rel_view.h"
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
static void put(CPUState* c,u32 p,u32 v) {write_be32(c->ram+(p&0x1FFFFFFFu),v);}
static void install(CPUState* c,u32 header,u32 prev,u32 next,u32 id,u32 start) {
    put(c,header,id);put(c,header+4,next);put(c,header+8,prev);
    put(c,header+12,2);put(c,header+16,header+0x40);put(c,header+28,3);
    put(c,header+0x48,start|1u);put(c,header+0x4C,8);
    put(c,start,0x3C6080AB);put(c,start+4,0x3863FF80);
}
static unsigned operand_bindings;
static bool reject_operands;
static u32 operands[2][2];
static int bind_operands(u32 id,u32 section,const u8* code,u32 size) {
    assert(id>=1 && id<=2 && section==1 && size==8 && code);
    ++operand_bindings;
    if(reject_operands)return 0;
    operands[id-1][0]=read_be32(code);operands[id-1][1]=read_be32(code+4);return 1;
}
static bool resolve(GcnNativeRel* r,CPUState* cpu,u32 address,u32* canonical,u32* bias) {
    const GcnNativeRelView* v=gcn_native_rel_view(r);
    u32 before_pc=0,before_bias=0,after_pc=0,after_bias=0;
    const bool before=v && gcn_native_rel_view_resolve(v,cpu,cpu->ram,address,&before_pc,&before_bias);
    const bool result=gcn_native_rel_resolve(r,cpu,address,canonical,bias);
    if(before)assert(result && before_pc==*canonical && before_bias==*bias);
    if(v) {
        const bool after=gcn_native_rel_view_resolve(v,cpu,cpu->ram,address,&after_pc,&after_bias);
        assert(after==result);
        if(after)assert(after_pc==*canonical && after_bias==*bias);
    }
    return result;
}

typedef struct {unsigned loads,unloads;bool allow;} Publication;
static bool publish(void* user,const GcnNativeRelPublication* batch,u32 count,bool loading) {
    Publication* observation=user;
    assert(count==2 || (loading && count==1));
    for(u32 i=0;i<count;++i) {
        const u32 section=batch[i].section->section;
        assert(batch[i].section->module_id==3 && (count==1 || section==i+1));
        assert(batch[i].address==0x80AB0100u+(section-1u)*8u);
        if(loading)assert(read_be32(batch[i].linked_code)==0x3C6080ABu+section-1u);
        else assert(!batch[i].linked_code);
    }
    if(!observation->allow)return false;
    if(loading)++observation->loads;else ++observation->unloads;
    return true;
}

static void test_publication(CPUState* cpu,const u32* words,const u32* masks) {
    const u32 header=0x80004200u,start=0x80AB0100u;
    const GcnNativeRelSection sections[]={
        {3,1,0xC0400100,8,words,masks},{3,2,0xC0400108,8,words,masks},
    };
    const GcnNativeRelCatalog catalog={GCN_NATIVE_REL_ABI,2,sections};
    GcnNativeRel* rel=gcn_native_rel_create(cpu,&catalog);assert(rel);
    put(cpu,0x800030C8u,header);
    install(cpu,header,0,0,3,start);
    put(cpu,header+12,3);
    put(cpu,header+0x50,(start+8u)|1u);put(cpu,header+0x54,8);
    put(cpu,start+8,0x3C8080ACu);put(cpu,start+12,0x3863FF80u);

    Publication observation={.allow=true};
    assert(!gcn_native_rel_linked(rel,header,publish,&observation));
    assert(!observation.loads && !gcn_native_rel_stats(rel).bindings);
    put(cpu,start+8,0x3C6080ACu);
    observation.allow=false;
    assert(!gcn_native_rel_linked(rel,header,publish,&observation));
    assert(!observation.loads && !gcn_native_rel_stats(rel).bindings);
    observation.allow=true;
    assert(gcn_native_rel_linked(rel,header,publish,&observation));
    assert(gcn_native_rel_linked(rel,header,publish,&observation));
    assert(observation.loads==1 && gcn_native_rel_stats(rel).bindings==2);
    /* A section whose live code no longer verifies stays bound but is not
     * current; refresh checks every binding and restoring the code
     * republishes only that section. */
    put(cpu,start+8,0x3C8080ACu);
    assert(gcn_native_rel_invalidate_code(rel,start+8,4));
    assert(!gcn_native_rel_refresh(rel,publish,&observation));
    assert(gcn_native_rel_current(rel,0) && !gcn_native_rel_current(rel,1));
    assert(observation.loads==1 && gcn_native_rel_stats(rel).bindings==2);
    put(cpu,start+8,0x3C6080ACu);
    assert(gcn_native_rel_invalidate_code(rel,start+8,4));
    assert(gcn_native_rel_refresh(rel,publish,&observation));
    assert(observation.loads==2 && gcn_native_rel_current(rel,1));
    put(cpu,0x800030C8u,0);
    assert(gcn_native_rel_unlinked(rel,header,publish,&observation));
    assert(observation.unloads==1);
    u32 address,bias;
    assert(!gcn_native_rel_resolve(rel,cpu,start,&address,&bias));
    gcn_native_rel_destroy(rel);
}

int main(int argc,char** argv) {
    assert(argc==2);const bool optimized=atoi(argv[1])!=0;

    CPUState c;assert(cpu_init(&c));
    u8* original=c.ram;
#ifdef _WIN32
    if(optimized) {
        c.ram=VirtualAlloc(NULL,c.ram_size,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);assert(c.ram);
    }
#endif
    static const u32 words[]={0x3C600000,0x38630000},masks[]={0xFFFF0000,0xFFFF0000};
    test_publication(&c,words,masks);
    static const GcnNativeRelSection sections[]={
        {1,1,0xC0400100,8,words,masks},{2,1,0xC0500100,8,words,masks}};
    const GcnNativeRelCatalog catalog={GCN_NATIVE_REL_ABI,2,sections};
    GcnNativeRel* r=gcn_native_rel_create(&c,&catalog);assert(r);
    if(optimized)assert(gcn_native_rel_enable_view(r));
    else assert(!gcn_native_rel_view(r));
    gcn_native_rel_set_operand_binder(r,bind_operands);
    u32 canonical=0,bias=0;assert(!resolve(r,&c,0x80AB0100,&canonical,&bias));
    put(&c,0x800030C8,0x80004000);
    install(&c,0x80004000,0,0x80004100,1,0x80AB0100);
    install(&c,0x80004100,0x80004000,0,2,0x80AB0180);
    for(unsigned i=0;i<128;i++) {
        assert(resolve(r,&c,0x80AB0104,&canonical,&bias));
        assert(canonical==0xC0400104 && canonical+bias==0x80AB0104);
        assert(resolve(r,&c,0x80AB0180,&canonical,&bias));
        assert(canonical==0xC0500100 && canonical+bias==0x80AB0180);
    }
    GcnNativeRelStats s=gcn_native_rel_stats(r);assert(s.bindings==2 && s.verifications==2);
    assert(operand_bindings==2 && operands[0][0]==0x3C6080AB && operands[1][1]==0x3863FF80);
    /* Relocation operands may change; the original instruction/register bits
     * must match. Invalidate through an uncached alias, preserving neighbours. */
    put(&c,0x80AB0100,0x3C6080CC);gcn_native_rel_invalidate(r,0xC0AB0100,4);
    assert(resolve(r,&c,0x80AB0100,&canonical,&bias));
    s=gcn_native_rel_stats(r);assert(s.verifications==3);
    assert(operand_bindings==3 && operands[0][0]==0x3C6080CC);
    put(&c,0x80AB0100,0x3C8080CC);gcn_native_rel_invalidate(r,0x00AB0100,4);
    assert(!resolve(r,&c,0x80AB0100,&canonical,&bias));
    assert(resolve(r,&c,0x80AB0180,&canonical,&bias));
    /* Unlinking and moving a same-ID module must invalidate its old placement
     * even when old code bytes remain in RAM and no ICBI touches them. */
    put(&c,0x80004004,0);assert(!resolve(r,&c,0x80AB0180,&canonical,&bias));
    install(&c,0x80004100,0x80004000,0,2,0x80BC0200);put(&c,0x80004004,0x80004100);
    assert(resolve(r,&c,0x80BC0204,&canonical,&bias));
    assert(canonical==0xC0500104 && canonical+bias==0x80BC0204);
    assert(!resolve(r,&c,0x80AB0180,&canonical,&bias));
    assert(!resolve(r,&c,0x80BC0201,&canonical,&bias));
    /* Rebinding prepares new real linked operands. A failed preparation must
     * reject dispatch even when opcode verification itself succeeds. */
    put(&c,0x80BC0200,0x3C6080DD);gcn_native_rel_invalidate(r,0x80BC0200,4);
    reject_operands=true;
    assert(!resolve(r,&c,0x80BC0200,&canonical,&bias));
    assert(operands[1][0]==0x3C6080AB);
    reject_operands=false;assert(resolve(r,&c,0x80BC0200,&canonical,&bias));
    assert(operands[1][0]==0x3C6080DD);
#ifdef _WIN32
    if(optimized) {
        /* Real kernel I/O into a watched metadata page must be prepared before
         * ReadFile: a user-mode VEH cannot recover a rejected kernel probe. */
        char folder[MAX_PATH],name[MAX_PATH];assert(GetTempPathA(sizeof(folder),folder));
        assert(GetTempFileNameA(folder,"gcr",0,name));
        HANDLE f=CreateFileA(name,GENERIC_READ|GENERIC_WRITE,0,NULL,OPEN_EXISTING,
            FILE_ATTRIBUTE_TEMPORARY|FILE_FLAG_DELETE_ON_CLOSE,NULL);assert(f!=INVALID_HANDLE_VALUE);
        const u8 invalid[4]={0};DWORD count=0;LARGE_INTEGER zero;zero.QuadPart=0;
        assert(WriteFile(f,invalid,4,&count,NULL) && count==4);
        assert(SetFilePointerEx(f,zero,NULL,FILE_BEGIN));
        assert(gcn_native_rel_prepare_write(r,0x80004100u,4));
        assert(ReadFile(f,c.ram+0x4100,4,&count,NULL) && count==4);CloseHandle(f);
        assert(!resolve(r,&c,0x80BC0200,&canonical,&bias));
        put(&c,0x80004100,2);assert(resolve(r,&c,0x80BC0200,&canonical,&bias));
    }
#endif
    put(&c,0x800030C8,0);assert(!resolve(r,&c,0x80BC0200,&canonical,&bias));
    gcn_native_rel_destroy(r);
#ifdef _WIN32
    if(optimized) {
        /* Successful close restores original writable backing. */
        *(volatile u32*)(c.ram+0x4000)=123;assert(VirtualFree(c.ram,0,MEM_RELEASE));c.ram=original;
    }
#else
    (void)original;
#endif
    cpu_free(&c);
    puts("native REL: live placement, masked operands, shared pages, invalidation, unload and rebind passed");return 0;
}
