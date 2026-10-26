/* SPDX-License-Identifier: MIT */
#include "si/si.h"
#include <stdio.h>
#define CHECK(x) do {if (!(x)) {fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main(void) {
    GcnSi si;gcn_si_init(&si);
    GcnSiPadInput a=GCN_SI_PAD_INPUT_NEUTRAL,b=a,out;
    a.buttons=0x100;a.stick_x=28;a.substick_x=220;a.substick_y=18;a.trigger_l=77;a.trigger_r=254;
    CHECK(!gcn_si_debug_schedule_input(0,&a));
    CHECK(gcn_si_debug_schedule_input(2,&a));
    CHECK(!gcn_si_debug_schedule_input(1,&b));
    CHECK(!gcn_si_debug_schedule_input(2,&b));
    CHECK(gcn_si_debug_schedule_input(4,&b));
    gcn_si_beam_poll(&si,0,1);CHECK(gcn_si_debug_get_input(&out) && out.buttons==0);
    gcn_si_beam_poll(&si,0,1);CHECK(gcn_si_debug_get_input(&out) && out.buttons==0x100 && out.stick_x==28);
    gcn_si_beam_poll(&si,GCN_SI_NUM_HALF_LINES_FOR_POLL,0); /* Real poll latch. */
    CHECK((si.ch[0].in_hi>>16)&0x100);
    CHECK(si.ch[0].in_lo==0xDC124DFEu);
    u64 field,applied;u32 pending;
    gcn_si_debug_schedule_state(&field,&pending,&applied);CHECK(field==2 && pending==1 && applied==1);
    gcn_si_beam_poll(&si,0,1);gcn_si_beam_poll(&si,0,1);
    CHECK(gcn_si_debug_get_input(&out) && out.buttons==0 && out.stick_x==128);
    CHECK(out.substick_x==128 && out.substick_y==128 && out.trigger_l==0 && out.trigger_r==0);
    for (unsigned i=0;i<64;i++) CHECK(gcn_si_debug_schedule_input(10+i,&a));
    CHECK(!gcn_si_debug_schedule_input(100,&a));
    CHECK(gcn_si_debug_set_input(0,0,0,0,0,0,0,0,0,0,0,0,0,0,1));
    gcn_si_debug_schedule_state(&field,&pending,&applied);CHECK(pending==0);
    return 0;
}
