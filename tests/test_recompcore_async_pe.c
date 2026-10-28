/* SPDX-License-Identifier: MIT
 * Real CP/PE/graphics owner with delayed renderer effects. These checks prove
 * register/completion order, not GPU output or title performance. */
#include "gcnllr/recompcore_graphics.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static GcnNativeGraphics g;
static CPUState cpu;
static u32 pi[16];
static GcnllrNativeGxConfig config;
static bool queued,ready,fail_service;
static unsigned drains,services,copies,finishes;
static const u8 bytes[8]={1,3,5,7,9,11,13,15};
static int start(const GcnllrNativeGxConfig* c){config=*c;return 1;}
static int fifo(const u8* p,u32 n){assert(n==32 && p[0]==0x61);queued=true;return 1;}
static int complete(void) {
    if(!queued)return 1;
    assert(config.write_copy(config.user,0x2000,bytes,8,0,0,0,0));++copies;
    assert(!memcmp(cpu.ram+0x2000,bytes,8));
    config.bp_write(config.user,0x48,0x1234);
    config.bp_write(config.user,0x45,2);++finishes;queued=false;return 1;
}
static int drain(void){++drains;return complete();}
static int service(void){++services;if(fail_service)return 0;return ready?complete():1;}
static void stop(void){}
static int present(const u8* p,u32 w,u32 h,u32 s){(void)p;(void)w;(void)h;(void)s;return 1;}
static const GcnllrNativeGxApi api={.abi=GCNLLR_NATIVE_GX_ABI,.start=start,.fifo=fifo,
    .drain=drain,.stop=stop,.present=present,.service=service};
static void cp_reg(u32 off,u32 value) {
    assert(gcn_native_graphics_write(&g,GCN_CP_BASE+off,2,value&0xffff));
    assert(gcn_native_graphics_write(&g,GCN_CP_BASE+off+2,2,value>>16));
}
int main(int argc,char** argv) {
    assert(argc==2);const bool cooperative=atoi(argv[1])!=0;
    assert(cpu_init(&cpu));gcn_native_graphics_init(&g,&cpu,pi);
    assert(gcn_native_graphics_start(&g,&api,"unused","unused",true));
    assert(gcn_native_graphics_write(&g,0xCC00300C,4,0x1000));
    assert(gcn_native_graphics_write(&g,0xCC003010,4,0x1020));
    assert(gcn_native_graphics_write(&g,0xCC003014,4,0x1000));
    cp_reg(GCN_CP_FIFO_BASE_LO,0x1000);cp_reg(GCN_CP_FIFO_END_LO,0x1020);
    cp_reg(GCN_CP_FIFO_WPTR_LO,0x1000);cp_reg(GCN_CP_FIFO_RPTR_LO,0x1000);
    assert(gcn_native_graphics_write(&g,GCN_CP_BASE+GCN_CP_CTRL,2,0x11));
    /* Ack an old finish and enable completion before posting new work. */
    assert(gcn_native_graphics_write(&g,GCN_PE_BASE+GCN_PE_CTRL,2,10));
    memset(cpu.ram+0x2000,0xA5,8);
    const u8 request[32]={0x61,0x45,0,0,2};
    assert(gcn_native_graphics_gather_bytes(&g,request,sizeof(request)));
    const unsigned before=drains;
    u64 value=~0ull;
    if(cooperative) {
        /* Command consumption is complete while raster work is still queued.
         * CP control/status and a same-value control write must not complete
         * that work, publish its RAM, or signal its future PE interrupt. */
        assert(gcn_native_graphics_read(&g,GCN_CP_BASE+GCN_CP_CTRL,2,&value));
        assert(value==0x11 && queued && copies==0 && finishes==0 && drains==before);
        assert(gcn_native_graphics_read(&g,GCN_CP_BASE+GCN_CP_STATUS,2,&value));
        assert((value&GCN_CP_STATUS_READ_IDLE) && gcn_cp_fifo_rw_distance(&g.cp)==0);
        assert(gcn_native_graphics_write(&g,GCN_CP_BASE+GCN_CP_CTRL,2,0x11));
        assert(queued && copies==0 && finishes==0 && drains==before && cpu.ram[0x2000]==0xA5);
    }
    assert(gcn_native_graphics_read(&g,GCN_PE_BASE+GCN_PE_TOKEN,2,&value));
    if(cooperative) {
        assert(value==0 && queued && copies==0 && finishes==0);
        assert(drains==before && !g.pe.signal_finish_interrupt && cpu.ram[0x2000]==0xA5);
        /* An acknowledgement while work is still pending does not force the
         * future completion into the past, or acknowledge that future IRQ. */
        assert(gcn_native_graphics_write(&g,GCN_PE_BASE+GCN_PE_CTRL,2,10));
        assert(!g.pe.signal_finish_interrupt && queued && drains==before);
    } else {
        assert(value==0x1234 && !queued && copies==1 && finishes==1 && drains==before+1);
    }
    ready=true;assert(gcn_native_graphics_advance(&g,12288));
    assert(copies==1 && finishes==1 && g.pe.signal_finish_interrupt && g.pe.finish_level);
    assert(!memcmp(cpu.ram+0x2000,bytes,8));
    assert(gcn_native_graphics_read(&g,GCN_PE_BASE+GCN_PE_TOKEN,2,&value) && value==0x1234);
    assert(gcn_native_graphics_write(&g,GCN_PE_BASE+GCN_PE_CTRL,2,10));
    assert(!g.pe.signal_finish_interrupt && !g.pe.finish_level);
    assert(!cpu.timebase); /* No synthetic guest time assigned by observations. */
    if(cooperative) {
        fail_service=true;value=~0ull;
        assert(gcn_native_graphics_read(&g,GCN_PE_BASE+GCN_PE_TOKEN,2,&value));
        assert(g.failed && value==0);
    }
    gcn_native_graphics_stop(&g);cpu_free(&cpu);
    printf("PE observation: %s; copy-before-token/finish, W1C, IRQ and terminal service passed\n",
        cooperative?"cooperative":"blocking floor");return 0;
}
