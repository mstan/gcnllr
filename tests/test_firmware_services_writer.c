/* SPDX-License-Identifier: MIT */
/* Exercise the actual adapted store helpers and bridge, including observation
 * boundaries and failed preparation after earlier stores. No guest ROM needed. */
#include "compat.h"
#include <stdio.h>
#include <stdlib.h>
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
static unsigned prepares,commits,writes,journals,fifos,buses,mode;
static bool reject_prepare,reject_commit;
static u8 expected[0x1000];
static u32 offset(u32 a) {return (a&0x1fffffffu)-0x10000u;}
static bool writing(void* u,CPUState* c,u32 a,u32 n) {
    (void)u;(void)c;(void)a;(void)n;++writes;return true;
}
static bool prepare(void* u,CPUState* c,u32 a,u32 n) {
    (void)u;const u32 p=a&0x1fffffffu;++prepares;
    CHECK(n && offset(a)+n<=sizeof(expected));
    CHECK(!memcmp(c->ram+p,expected+offset(a),n));
    /* A GPU-owned byte must become current before its write journal runs. */
    if(mode==3 && prepares==1)c->ram[p]=expected[offset(a)]=0x7a;
    return !(reject_prepare && prepares==2);
}
static bool commit(void* u,CPUState* c,u32 a,u32 n) {
    (void)u;++commits;CHECK(n && offset(a)+n<=sizeof(expected));
    for(u32 i=0;i<n;i++)CHECK(expected[offset(a)+i]!=0);
    CHECK(!memcmp(c->ram+(a&0x1fffffffu),expected+offset(a),n));
    return !reject_commit;
}
static void journal(u32 a,u32 n,void* u) {
    CPUState* c=u;++journals;
    CHECK(!memcmp(c->ram+a,expected+offset(a),n));
}
static bool fifo(void* u,CPUState* c,const u8* p,u32 n) {
    (void)u;(void)c;CHECK(n==1 && *p==0x61);++fifos;
#if GCNLLR_FIRMWARE_SPANS
    CHECK(commits==1);
#endif
    return true;
}
static void bus(CPUState* c,u32 a,u64 v,u8 n) {
    (void)c;CHECK(a==0xcc008000u && v==0x61 && n==1);++buses;
#if GCNLLR_FIRMWARE_SPANS
    CHECK(commits==2);
#endif
}
static void store8(CPUState* c,u32 a,u8 value) {
    mem_write8(c,a,value);if(!gcn_firmware_services_failed())expected[offset(a)]=value;
}
static void store16(CPUState* c,u32 a,u16 value) {
    mem_write16(c,a,value);if(!gcn_firmware_services_failed())write_be16(expected+offset(a),value);
}
static void store32(CPUState* c,u32 a,u32 value) {
    mem_write32(c,a,value);if(!gcn_firmware_services_failed())write_be32(expected+offset(a),value);
}
int gcn_ipl_math(CPUState* c) {
    if(mode==1) {
        for(u32 i=0;i<36;i++)store32(c,0x80010000u+i*16,0x11223344u+i);
    } else if(mode==0) {
        store8(c,0x80010000u,0x11);store8(c,0xc0010001u,0x22);
        store16(c,0x80010002u,0x3344);store32(c,0x80010004u,0x55667788);
        store16(c,0x80010002u,0x9988);
        const u8 command=0x61;CHECK(gcn_fifo_try_submit(c,&command,1));
        store32(c,0x80010100u,0x12345678);gcn_ipl_bus_write(c,0xcc008000u,0x61,1);
        store32(c,0x80010200u,0x89abcdef);store32(c,0x80010204u,0x12345678);
    } else {
        store8(c,0x80010000u,0x11);store8(c,0x80010001u,0x22);
    }
    gcn_ipl_spent=13;c->pc=c->lr;return 1;
}
int gcn_ipl_gx(CPUState* c){(void)c;return 0;}
int gcn_ipl_font(CPUState* c){(void)c;return 0;}
u32 gcn_ipl_font_layout_cost(CPUState* c){(void)c;return 0;}
u32 gcn_ipl_gx_su_cost(CPUState* c,u32 sp){(void)c;(void)sp;return 0;}
u32 gcn_ipl_gx_begin_cost(CPUState* c){(void)c;return 0;}
static void reset(CPUState* c) {
    memset(c->ram+0x10000,0,sizeof(expected));memset(expected,0,sizeof(expected));
    prepares=commits=writes=journals=fifos=buses=0;reject_prepare=reject_commit=false;
    c->exception=0;c->pc=0x81339f14u;c->lr=0x80000004u;
    c->downcount=0;c->cycle_budget=c->cycle_deadline_budget=1000;
    GcnFirmwareServices config={NULL,writing,fifo,prepare,commit};gcn_firmware_services_bind(&config);
}
int main(void) {
    CPUState c;CHECK(cpu_init(&c));c.external_write=bus;
    g_mem_write_journal=journal;g_mem_write_journal_user=&c;
    reset(&c);mode=0;c.reserve_valid=true;c.reserve_addr=0x80010000u;
    CHECK(gcn_firmware_services_call(&c,c.pc));
    CHECK(!c.reserve_valid && !c.exception && !gcn_firmware_services_failed());
    CHECK(journals==8 && fifos==1 && buses==1 && c.pc==c.lr && c.downcount==-13);
#if GCNLLR_FIRMWARE_SPANS
    CHECK(prepares==8 && commits==3 && writes==0);
#else
    CHECK(prepares==0 && commits==0 && writes==8);
#endif
    reset(&c);mode=1;CHECK(gcn_firmware_services_call(&c,c.pc));
    CHECK(journals==36 && !c.exception);
#if GCNLLR_FIRMWARE_SPANS
    CHECK(prepares==36 && commits==36 && writes==0);
    /* Preparation failure must publish earlier real stores, never journal or
     * store the rejected byte, and stop rather than fall back to guest code. */
    reset(&c);mode=2;reject_prepare=true;
    CHECK(gcn_firmware_services_call(&c,c.pc));
    CHECK(prepares==2 && commits==1 && journals==1);
    CHECK(c.ram[0x10000]==0x11 && c.ram[0x10001]==0 && gcn_firmware_services_failed());
    CHECK(c.exception&PPC_EXC_PROGRAM);CHECK(!gcn_ipl_flush_writes(&c) && commits==1);
    reset(&c);mode=3;CHECK(gcn_firmware_services_call(&c,c.pc));
    CHECK(prepares==2 && journals==2 && commits==1 && !c.exception);
    reset(&c);mode=2;reject_commit=true;CHECK(gcn_firmware_services_call(&c,c.pc));
    CHECK(commits==1 && journals==2 && gcn_firmware_services_failed());
    CHECK(c.exception&PPC_EXC_PROGRAM);CHECK(!gcn_ipl_flush_writes(&c) && commits==1);
#endif
    /* Outside an admitted native call, even spans keep immediate publication. */
    reset(&c);mode=2;store8(&c,0x80010000u,0x42);
    CHECK(writes==1 && prepares==0 && commits==0 && journals==1);
    g_mem_write_journal=NULL;cpu_free(&c);return 0;
}
