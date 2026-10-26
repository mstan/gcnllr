/* SPDX-License-Identifier: MIT */
#include "cpu/native_code.h"
#include "cpu/aot_module.h"
#include <stdio.h>

static const GcnAotRange range = {0x80000C00u,0x80000D00u};
static u64 hash;
static u8 state;
static GcnAotModule module = {&range,&hash,&state,1};
static unsigned invalidations;
static int call(CPUState* cpu, u32 pc) {
    return gcn_aot_module_dispatchable(&module,cpu,pc,NULL);
}
static void invalidate(u32 address,u32 size) {
    ++invalidations;
    gcn_aot_module_invalidate(&module,address,size);
}
#define CHECK(condition) do { if (!(condition)) {fprintf(stderr,"FAIL line %d\n",__LINE__);return 1;} } while(0)

int main(void) {
    CPUState cpu;
    cpu_init(&cpu);
    /* Redundant ordinary stores can elide bookkeeping, but consuming a miss
     * CRC must rearm dirtiness through all aliases. Crossing pages must mark
     * both, even when the first page was already quiet. */
    const u32 aliases[]={0x5000u,0x80005000u,0xC0005000u};
    gcn_native_code_note_store(aliases[0],4);
    CHECK(gcn_native_store_pages[5]==GCN_NATIVE_STORE_DIRTY);
    for(unsigned i=0;i<3;i++) {
        CHECK(gcn_native_code_page_content_stale_take(aliases[i]));
        CHECK(!gcn_native_code_page_content_stale_take(aliases[i]));
        gcn_native_code_note_store(aliases[i],4);
        gcn_native_code_note_store(aliases[i],4);
        CHECK(gcn_native_store_pages[5]==GCN_NATIVE_STORE_DIRTY);
    }
    gcn_native_code_note_store(0x80005FFCu,8);
    CHECK(gcn_native_code_is_invalid(0x6000));
    CHECK(gcn_native_code_page_content_stale_take(0x6000));
    /* Registering an observer after a page became quiet revokes elision. */
    gcn_native_code_note_store(0xC00,4);
    CHECK(gcn_native_store_pages[0]==GCN_NATIVE_STORE_DIRTY);
    hash = gcn_aot_fnv1a64(cpu.ram+0xC00,0x100);
    gcn_native_code_set_candidate(0xC00,0xD00,call,invalidate);
    CHECK(gcn_native_store_pages[0]&GCN_NATIVE_STORE_OBSERVED);
    gcn_native_code_reset();
    CHECK(gcn_native_code_try_candidate(&cpu,0xC00));
    unsigned before=invalidations;
    gcn_native_code_note_store(0xC00,4);
    gcn_native_code_note_store(0x80000C00,4);
    CHECK(invalidations==before+2 && gcn_native_code_try_candidate(&cpu,0xC00));
    before=invalidations;
    /* Mutable data elsewhere on the same page must not revoke verified code. */
    cpu.ram[0x40]=1;
    gcn_native_code_invalidate(0x80000040,4);
    CHECK(invalidations==before && gcn_native_code_try_candidate(&cpu,0xC00));
    /* Changed executable bytes must be rejected through every RAM alias. */
    cpu.ram[0xC00]=1;
    gcn_native_code_invalidate(0xC0000C00,4);
    CHECK(!gcn_native_code_try_candidate(&cpu,0xC00));
    cpu.ram[0xC00]=0;
    gcn_native_code_invalidate(0x00000C00,4);
    CHECK(gcn_native_code_try_candidate(&cpu,0xC00));
    CHECK(gcn_native_code_is_invalid(0xC00)); /* original fence was not cleared */
    CHECK(!gcn_native_code_try_candidate(&cpu,0x80000C00)); /* don't change guest PC namespace */
    gcn_native_code_set_candidate(0,0,NULL,NULL);
    /* Lookup hints must survive gaps, two chunks sharing a page, colliding
     * pages, RAM aliases and code mutation without weakening verification. */
    const GcnAotRange ranges[]={{0x80002010u,0x80002020u},
        {0x80002030u,0x80002040u},{0x80042010u,0x80042020u}};
    u64 hashes[3];u8 states[3]={0};
    GcnAotModule nearby={ranges,hashes,states,3};
    for(unsigned i=0;i<3;i++) hashes[i]=gcn_aot_fnv1a64(cpu.ram+(ranges[i].start-GC_RAM_BASE),16);
    for(unsigned pass=0;pass<32;pass++) for(unsigned i=0;i<3;i++) {
        u32 index=99,pc=ranges[i].start;
        if(pass%3==1)pc&=0x1FFFFFFFu;
        else if(pass%3==2)pc|=0x40000000u;
        CHECK(gcn_aot_module_dispatchable(&nearby,&cpu,pc,&index) && index==i);
        CHECK(!gcn_aot_module_dispatchable(&nearby,&cpu,0x80002024u,NULL));
    }
    CHECK(nearby.verifications==3);
    cpu.ram[0x2030]=1;gcn_aot_module_invalidate(&nearby,0xC0002030u,1);
    CHECK(!gcn_aot_module_dispatchable(&nearby,&cpu,0x2030u,NULL));
    cpu.ram[0x2030]=0;gcn_aot_module_invalidate(&nearby,0x2030u,1);
    CHECK(gcn_aot_module_dispatchable(&nearby,&cpu,0x80002030u,NULL));
    cpu_free(&cpu);
    return 0;
}
