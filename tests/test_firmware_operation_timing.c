/* SPDX-License-Identifier: MIT */
#include "gcnllr/firmware_services.h"
#include "cycle_domain.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
extern u64 gcn_ipl_spent;
bool g_ppc_guest_aliases_overlap_mem1;
u32 g_ppc_guest_alias_generation;
PPCMemWriteJournal g_mem_write_journal;
void* g_mem_write_journal_user;
bool ppc_guest_alias_resolve(u32 a,u32 n,u8** p,u32* offset){(void)a;(void)n;(void)p;(void)offset;return false;}
int gcn_ipl_math(CPUState* c){
    if(c->pc!=0x81339F14u)return 0;
    ++c->gpr[3];c->pc=c->lr;gcn_ipl_spent=13;return 1;
}
int gcn_ipl_gx(CPUState* c){(void)c;return 0;}
int gcn_ipl_font(CPUState* c){
    if(c->pc!=0x81308B6Cu)return 0;
    ++c->gpr[3];c->pc=c->lr;gcn_ipl_spent=c->gpr[7];return 1;
}
u32 gcn_ipl_font_layout_cost(CPUState* c){return c->gpr[7];}
u32 gcn_ipl_gx_su_cost(CPUState* c,u32 sp){(void)c;(void)sp;return 0;}
u32 gcn_ipl_gx_begin_cost(CPUState* c){(void)c;return 0;}
static bool writing(void* p,CPUState* c,u32 a,u32 n){(void)p;(void)c;(void)a;(void)n;return true;}
static bool fifo(void* p,CPUState* c,const u8* b,u32 n){(void)p;(void)c;(void)b;(void)n;return true;}
static u64 credited;
static void advance(CPUState* c,u64 cycles,void* p){(void)c;(void)p;credited+=cycles;}
static CPUState context(void){
    CPUState c={0};c.pc=0x81339F14u;c.lr=0x80001000;
    c.cycle_budget=100;c.cycle_deadline_budget=15;c.downcount=-3;return c;
}
int main(void){
    GcnFirmwareServices config={0};config.writing=writing;config.fifo=fifo;gcn_firmware_services_bind(&config);
    CPUState c=context(),before=c;
#if GCNLLR_FIRMWARE_ATOMIC_LIMIT
    CHECK(gcn_firmware_services_call(&c,c.pc));
    CHECK(c.pc==c.lr && c.gpr[3]==1 && c.downcount==-16 && !c.exception);
    /* The real shared owner credits the entire prefix plus native operation,
     * even though that exceeds the interior event window. No clamping/refund. */
    BluewakeCycleDomain domain;bluewake_cycle_domain_init(&domain,100,advance,NULL,NULL);
    CHECK(bluewake_cycle_domain_end_turn(&domain,&c)==16);
    CHECK(credited==16 && domain.absolute_cycles==16 && c.downcount==0);
#else
    CHECK(!gcn_firmware_services_call(&c,c.pc) && !memcmp(&c,&before,sizeof(c)));
#endif
    c=context();c.cycle_deadline_budget=100;
    CHECK(gcn_firmware_services_call(&c,c.pc) && c.downcount==-16 && c.pc==c.lr);
    c=context();c.cycle_budget=3;before=c;
    CHECK(!gcn_firmware_services_call(&c,c.pc) && !memcmp(&c,&before,sizeof(c)));
    c=context();c.cycle_deadline_budget=3;before=c;
    CHECK(!gcn_firmware_services_call(&c,c.pc) && !memcmp(&c,&before,sizeof(c)));
    c=context();c.pc=0x81308B6C;c.gpr[7]=40000;before=c;
    CHECK(!gcn_firmware_services_call(&c,c.pc) && !memcmp(&c,&before,sizeof(c)));
    c.cycle_budget=c.cycle_deadline_budget=50000;
    CHECK(gcn_firmware_services_call(&c,c.pc) && c.downcount==-40003 && c.pc==c.lr);
    CHECK(!gcn_firmware_services_failed());puts("native operation timing: strict/bounded admission and full earned-cycle retirement pass");return 0;
}
