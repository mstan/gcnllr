/* SPDX-License-Identifier: MIT */
#include "direct_fast.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}} while(0)
static u8 ram[0x5000];
static const GcnAotRange ranges[]={{0x80001000,0x80002000},{0x80002000,0x80003000},
    {0x80003010,0x80003020},{0x80004000,0x80004010}};
static u64 hashes[4];
u8 gcn_native_chunk_states[4];
static GcnAotModule module={ranges,hashes,gcn_native_chunk_states,4};
GcnNativeBoundary gcn_native_boundary;
PPCHostCall gcn_native_previous_call;
FixtureTiming gcn_donor_timing={128,0};
unsigned bw_direct_depth;
static unsigned cold,calls;
static void body(CPUState*c) {calls++;c->pc+=4;}
DolRecompFunction dolrecomp_find_original(u32 pc) {
    if (pc&3) return NULL;
    for(unsigned i=0;i<4;i++)if(pc>=ranges[i].start && pc<ranges[i].end)return body;
    return NULL;
}
int gcn_donor_service_try(CPUState*c,u32 pc) {(void)c;(void)pc;return 0;}
bool gcn_native_code_cold(CPUState*c,u32 pc) {cold++;return gcn_aot_module_dispatchable(&module,c,pc,NULL);}
static bool observed(CPUState*c,u32 pc) {(void)c;(void)pc;return false;}
int main(void) {
    CPUState cpu={0};cpu.ram=ram;cpu.ram_size=sizeof ram;cpu.msr=0x8000;
    /* These are explicit quiet-machine inputs; real latch bindings are covered
     * separately by native_live_boundary_contract. No module state is faked. */
    u32 cause=0,mask=1;bool dec=false;int zero=0;
    gcn_native_boundary=(GcnNativeBoundary){&cause,&mask,&dec,&zero,&zero,&zero,&zero,&zero,true};
    for(unsigned i=0;i<4;i++) {
        hashes[i]=gcn_aot_fnv1a64(ram+ranges[i].start-0x80000000,ranges[i].end-ranges[i].start);
        CHECK(gcn_native_direct_ready(&cpu,ranges[i].start));
        CHECK(gcn_native_direct_ready(&cpu,ranges[i].end-4));
    }
    CHECK(cold==4 && module.verifications==4);
    for(u32 pc=0x80000000;pc<0x80005000;pc++) {
        CHECK(gcn_native_direct_ready(&cpu,pc)==(dolrecomp_find_original(pc)!=NULL));
    }
    CHECK(cold==4); /* verified warm entries and gaps do not hash */
    CHECK(!gcn_native_direct_ready(&cpu,0xC0001000)); /* preserve PC namespace */
    ram[0x2010]=1;gcn_aot_module_invalidate(&module,0xC0002010,1);
    CHECK(!gcn_native_direct_ready(&cpu,0x80002000));
    ram[0x2010]=0;gcn_aot_module_invalidate(&module,0x2010,1);
    CHECK(gcn_native_direct_ready(&cpu,0x80002000));
    CHECK(gcn_native_call_translated(&cpu,0x80001000));
    CHECK(calls==1 && cpu.pc==0x80001004 && bw_direct_depth==0);
    cause=1;CHECK(!gcn_native_call_translated(&cpu,0x80001000));CHECK(calls==1 && cause==1);
    cause=0;gcn_donor_timing.downcount=-128;
    CHECK(!gcn_native_direct_ready(&cpu,0x80001000));gcn_donor_timing.downcount=0;
    gcn_native_previous_call=observed;CHECK(!gcn_native_direct_ready(&cpu,0x80001000));
    CHECK(calls==1);return 0;
}
