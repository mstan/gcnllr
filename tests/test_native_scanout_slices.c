/* SPDX-License-Identifier: MIT
 * Real machine owner: a partially superseded full image must not take the
 * whole-image VI fast path, and observation must preserve newer CPU bytes. */
#include "gcnllr/recompcore_graphics.h"
#include "gcnllr/memory_access.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <string.h>
static GcnNativeGraphics g;
static CPUState cpu;
static GcnllrNativeGxConfig config;
static GcnllrNativeGxCopy copies[4];
static u8 pages[GCN_NATIVE_MEMORY_PAGE_COUNT];
static u32 pi[16];
static unsigned compositions,materializations,ram_presents;
static int start(const GcnllrNativeGxConfig* c){config=*c;return 1;}
static int fifo(const u8* p,u32 n){(void)p;(void)n;return 1;}
static int drain(void){return 1;}
static void stop(void){}
static void release_copy(u64 token){(void)token;}
static int present_copy(u64 token,u32 w,u32 h,u32 s) {
    (void)token;(void)w;(void)h;(void)s;
    assert(!"A fragmented full image must not bypass row ownership");return 0;
}
static int materialize(u64 token) {
    assert(token && token<4);const GcnllrNativeGxCopy* c=copies+token;
    u8 bytes[48];memset(bytes,(int)token,sizeof(bytes));++materializations;
    return config.write_copy(config.user,c->address,bytes,c->row_bytes*c->rows,
        GCNLLR_NATIVE_GX_COPY_DISPLAY|GCNLLR_NATIVE_GX_COPY_MATERIALIZING,c->row_bytes/2,c->rows,c->stride);
}
static int present(const u8* p,u32 w,u32 h,u32 stride) {
    assert(w==4 && h==6 && stride==8);++ram_presents;
    for(unsigned y=0;y<6;y++)for(unsigned x=0;x<8;x++)
        assert(p[y*8+x]==(y==2 || y==3?0x77:y==0 && x>=4?3:1));
    return 1;
}
static int present_spans(const GcnllrNativeGxScanoutSpan* p,u32 n,u32 w,u32 h) {
    assert(n==3 && w==4 && h==6);++compositions;
    assert(p[0].token==1 && p[0].source_offset==0 && p[0].destination_offset==0 && p[0].size==16);
    assert(p[1].token==(compositions==1?2:0) && p[1].destination_offset==16 && p[1].size==16);
    assert(p[1].source_offset==(compositions==1?0:0x3010));
    assert(p[2].token==1 && p[2].source_offset==32 && p[2].destination_offset==32 && p[2].size==16);
    return 1;
}
static const GcnllrNativeGxApi api={.abi=GCNLLR_NATIVE_GX_ABI,.start=start,.fifo=fifo,
    .drain=drain,.stop=stop,.present=present,.service=drain,
    .capabilities=GCNLLR_NATIVE_GX_COMPLETED_SCANOUT|GCNLLR_NATIVE_GX_RESIDENT_COPY|
        GCNLLR_NATIVE_GX_COMPOSED_SCANOUT|GCNLLR_NATIVE_GX_DEFERRED_RETIREMENT,
    .materialize_copy=materialize,.release_copy=release_copy,.present_copy=present_copy,.present_spans=present_spans};
int main(void) {
    assert(cpu_init(&cpu));gcn_native_graphics_init(&g,&cpu,pi);
    assert(gcn_native_graphics_residency(&g,pages,GCN_NATIVE_MEMORY_PAGE_COUNT));
    assert(gcn_native_graphics_start(&g,&api,"unused","unused",true));
    copies[1]=(GcnllrNativeGxCopy){1,0x3000,8,6,8,GCNLLR_NATIVE_GX_COPY_DISPLAY};
    copies[2]=(GcnllrNativeGxCopy){2,0x3010,8,2,8,GCNLLR_NATIVE_GX_COPY_DISPLAY};
    assert(config.own_copy(config.user,copies+1) && config.own_copy(config.user,copies+2));
    assert(!materializations && gcn_native_graphics_present(&g,0x3000,4,6,8));
    assert(compositions==1 && !materializations && !ram_presents);
    assert(gcn_native_graphics_prepare_memory(&g,0x3010,16,true));
    memset(cpu.ram+0x3010,0x77,16);
    assert(materializations==1 && gcn_native_graphics_present(&g,0x3000,4,6,8));
    assert(compositions==2 && materializations==1 && !ram_presents);
    /* A partial row declines native row composition and reconstructs exact
     * RAM. Materializing the old source must preserve both kinds of holes. */
    copies[3]=(GcnllrNativeGxCopy){3,0x3004,4,1,4,GCNLLR_NATIVE_GX_COPY_DISPLAY};
    assert(config.own_copy(config.user,copies+3));
    assert(gcn_native_graphics_present(&g,0x3000,4,6,8));
    assert(ram_presents==1 && materializations==3 && !g.failed);
    gcn_native_graphics_stop(&g);cpu_free(&cpu);
}
