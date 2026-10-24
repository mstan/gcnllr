/* SPDX-License-Identifier: MIT */
#include "gp/gp.h"
#include "cpu/fifo_submit.h"
#include "debug/rings.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}} while(0)
/* This test uses the real gather/CP devices without a GPU consumer. */
void gcn_gx_pipeline_drain(void) {}
static void history(int enabled) {
#ifdef _WIN32
    _putenv_s("GCN_DEBUG_HISTORY",enabled ? "1":"0");
#else
    setenv("GCN_DEBUG_HISTORY",enabled ? "1":"0",1);
#endif
    gcn_rings_init();
}
int main(void) {
    CPUState cpu;CHECK(cpu_init(&cpu));
    for(unsigned start=0;start<32;start++) {
        GcnPi pi={0};GcnCp cp;GcnGp gp;gcn_cp_init(&cp);gcn_gp_init(&gp,&pi,&cp);
        cp.gp_link_enable=1;
        pi.reg[GCN_PI_FIFO_BASE>>2]=0x1000;pi.reg[GCN_PI_FIFO_END>>2]=0x1060;pi.reg[GCN_PI_FIFO_WPTR>>2]=0x1000;
        memset(cpu.ram+0x1000,0xa5,128);u8 expected[128];memset(expected,0xa5,128);
        u8 stream[2048];unsigned length=start,flushed=0,pointer=0;
        gp.count=start;
        for(unsigned i=0;i<start;i++)stream[i]=gp.stage[i]=(u8)(i+19);
        for(unsigned n=0;n<256;n++) {
            static const unsigned sizes[]={4,4,4,1,2,4,3,0,8};
            unsigned size=sizes[n%(sizeof(sizes)/sizeof(*sizes))],width=size>4 ? 4:size;
            u32 value=0x12345678u^(n*0x0103070bu);
            const u8 bytes[4]={value>>24,value>>16,value>>8,value};
            for(unsigned i=4-width;i<4;i++)stream[length++]=bytes[i];
            gcn_gp_write(&gp,&cpu,GCN_GP_BASE+(n%8)*4,value,size);
            while(length-flushed>=32) {
                memcpy(expected+pointer,stream+flushed,32);flushed+=32;pointer=(pointer+32)%128;
            }
            CHECK(gp.count==length-flushed);
            CHECK(!memcmp(gp.stage,stream+flushed,gp.count));
            CHECK(!memcmp(cpu.ram+0x1000,expected,128));
            CHECK(pi.reg[GCN_PI_FIFO_WPTR>>2]==0x1000+pointer);
            CHECK(gcn_cp_fifo_rw_distance(&cp)==flushed);
        }
        gcn_cp_init(&cp);gcn_gp_init(&gp,&pi,&cp);cp.gp_link_enable=1;
        pi.reg[GCN_PI_FIFO_WPTR>>2]=0x1000;memset(cpu.ram+0x1000,0xA5,128);
        gp.count=start;memcpy(gp.stage,stream,start);
        history(0);gcn_fifo_set_writer(&cpu,gcn_gp_write_stream,&gp);
        CHECK(gcn_fifo_try_submit(&cpu,stream+start,length-start));
        CHECK(gp.count==length-flushed && !memcmp(gp.stage,stream+flushed,gp.count));
        CHECK(!memcmp(cpu.ram+0x1000,expected,128));
        CHECK(pi.reg[GCN_PI_FIFO_WPTR>>2]==0x1000+pointer && gcn_cp_fifo_rw_distance(&cp)==flushed);
        CPUState other=cpu;CHECK(!gcn_fifo_try_submit(&other,stream,1));
        cpu.external_user_data=&gp;CHECK(!gcn_fifo_try_submit(&cpu,stream,1));cpu.external_user_data=NULL;
        history(1);CHECK(!gcn_fifo_try_submit(&cpu,stream,1));
        history(0);gcn_fifo_set_writer(NULL,NULL,NULL);CHECK(!gcn_fifo_try_submit(&cpu,stream,1));
    }
    cpu_free(&cpu);return 0;
}
