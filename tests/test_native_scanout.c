/* SPDX-License-Identifier: MIT */
#include "gcnllr/recompcore_graphics.h"
#include "gcnllr/memory_access.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdlib.h>
#include <string.h>
static GcnNativeGraphics g;
static CPUState cpu;
static GcnllrNativeGxConfig config;
static u8 pages[GCN_NATIVE_MEMORY_PAGE_COUNT];
static u32 pi[16];
static unsigned compositions,materializations,ram_presents;
static int start(const GcnllrNativeGxConfig* c){config=*c;return 1;}
static int fifo(const u8* p,u32 n){(void)p;(void)n;return 1;}
static int drain(void){return 1;}
static void stop(void){}
static void release_copy(u64 token){(void)token;}
static int present_copy(u64 token,u32 w,u32 h,u32 s){(void)token;(void)w;(void)h;(void)s;return 0;}
static int materialize(u64 token) {
    u8 bytes[32];memset(bytes,(int)token,sizeof(bytes));++materializations;
    return config.write_copy(config.user,0x2000+(u32)(token-1)*32,bytes,32,
        GCNLLR_NATIVE_GX_COPY_DISPLAY|GCNLLR_NATIVE_GX_COPY_MATERIALIZING,6,2,16);
}
static int present(const u8* p,u32 w,u32 h,u32 s) {
    assert(w==4 && h==6 && s==8);++ram_presents;
    for(u32 y=0;y<h;y++)for(u32 x=0;x<8;x++)
        assert(p[y*s+x]==(y==2 && x<4 ? 0x77:y/2+1));
    return 1;
}
static int present_spans(const GcnllrNativeGxScanoutSpan* p,u32 n,u32 w,u32 h) {
    assert(n==6 && w==4 && h==6);++compositions;
    for(u32 y=0;y<h;y++) {
        if(compositions==2 && (y==2 || y==3)) {
            assert(!p[y].token && p[y].source_offset==0x2004+y*16);
            for(u32 x=0;x<8;x++)assert(config.mem1[p[y].source_offset+x]==(y==2 && x<4?0x77:2));
        } else assert(p[y].token==y/2+1 && p[y].source_offset==(y%2)*12+4);
        assert(p[y].destination_offset==y*8 && p[y].size==8);
    }
    return 1;
}
static const GcnllrNativeGxApi api={.abi=GCNLLR_NATIVE_GX_ABI,.start=start,.fifo=fifo,
    .drain=drain,.stop=stop,.present=present,.service=drain,
    .capabilities=GCNLLR_NATIVE_GX_COMPLETED_SCANOUT|GCNLLR_NATIVE_GX_RESIDENT_COPY|GCNLLR_NATIVE_GX_COMPOSED_SCANOUT,
    .materialize_copy=materialize,.release_copy=release_copy,.present_copy=present_copy,.present_spans=present_spans};
int main(void) {
    assert(cpu_init(&cpu));gcn_native_graphics_init(&g,&cpu,pi);
    assert(gcn_native_graphics_residency(&g,pages,GCN_NATIVE_MEMORY_PAGE_COUNT));
    assert(gcn_native_graphics_start(&g,&api,"unused","unused",true));
    memset(cpu.ram+0x2000,0xA5,96);
    for(u64 token=1;token<=3;token++) {
        const GcnllrNativeGxCopy copy={token,0x2000+(u32)(token-1)*32,12,2,16,GCNLLR_NATIVE_GX_COPY_DISPLAY};
        assert(config.own_copy(config.user,&copy));
    }
    assert(gcn_native_graphics_present(&g,0x2004,4,6,16));
    assert(compositions==1 && !materializations && !ram_presents);
    assert(gcn_resident_memory_owned_range(g.resident,0x2004,8));
    assert(!gcn_resident_memory_owned_range(g.resident,0x200C,4));
    for(u32 n=0;n<96;n++)assert(cpu.ram[0x2000+n]==0xA5);
    /* A real CPU overwrite materializes its affected producer and removes
     * that ownership. A mixed RAM/GPU frame snapshots only the CPU-owned
     * rows and observes the edit, keeping the other generations on the GPU. */
    assert(gcn_native_graphics_prepare_memory(&g,0x2024,4,true));
    memset(cpu.ram+0x2024,0x77,4);
    assert(gcn_native_graphics_present(&g,0x2004,4,6,16));
    assert(compositions==2 && materializations==1 && !ram_presents && !g.failed);
    for(u32 row=0;row<6;row++)for(u32 x=12;x<16;x++)assert(cpu.ram[0x2000+row*16+x]==0xA5);
    assert(gcn_resident_memory_flush(g.resident));
    assert(gcn_native_graphics_present(&g,0x2004,4,6,16));
    assert(compositions==2 && materializations==3 && ram_presents==1 && !g.failed);
    gcn_native_graphics_stop(&g);cpu_free(&cpu);return 0;
}
