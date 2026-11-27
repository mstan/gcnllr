/* SPDX-License-Identifier: MIT
 * Register/memory/order contract, using a renderer double. Real GPU output is
 * covered separately; this test does not claim rendering or firmware boot.
 */
#include "gcnllr/recompcore_graphics.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
static GcnNativeGraphics g;
static CPUState cpu;
static u32 pi[16];
static GcnllrNativeGxConfig config;
static u8 received[512];
static u32 submitted;
static unsigned drains,services;
static bool pending_copy;
static int start(const GcnllrNativeGxConfig* c) {config=*c;return 1;}
static bool start_refused;
static int refuse_start(const GcnllrNativeGxConfig* c) {(void)c;start_refused=true;return 0;}
static int fifo(const u8* bytes,u32 size) {
    assert(submitted+size<=sizeof(received));
    memcpy(received+submitted,bytes,size);submitted+=size;
    /* The first packet is the actual draw-done opcode in the fixture. */
    if (bytes[0]==0x61 && bytes[1]==0x45 && bytes[4]==2)
        config.bp_write(config.user,0x45,2);
    return 1;
}
static int drain(void) {++drains;return 1;}
static int service(void) {
    ++services;
    if(pending_copy) {
        const u8 bytes[8]={1,2,3,4,5,6,7,8};pending_copy=false;
        return config.write_copy(config.user,0x2000,bytes,8,1,4,1,8);
    }
    return 1;
}
static unsigned ram_presents;
static u8 presented_byte;
static bool mutate_present;
static int present(const u8* b,u32 w,u32 h,u32 s) {
    (void)w;(void)h;(void)s;
    if(mutate_present) {cpu.ram[0x2002]=0x44;++g.xfb_generation;mutate_present=false;}
    presented_byte=b[2];++ram_presents;return 1;
}
static bool stop_failure,stopped;
static void stop(void) {stopped=true;}
static void status(GcnllrNativeGxStatus* s) {memset(s,0,sizeof(*s));s->failed=stopped && stop_failure;}
static unsigned materializations,releases,resident_presents;
static unsigned logical_writes;
static void logical_write(void* user,u32 address,u32 size) {
    assert(user==&cpu && address==0x5000 && size==8);++logical_writes;
}
static int materialize(u64 token) {
    assert(token==71 || token==72 || token==73);
    const u8 bytes[8]={1,2,3,4,5,6,7,8};++materializations;
    if(token==73)return config.write_copy(config.user,0x5000,bytes,8,2,0,0,0);
    return config.write_copy(config.user,0x5000,bytes,8,3,4,1,8);
}
static void release_copy(u64 token) {assert(token==71 || token==72 || token==73);++releases;}
static int present_copy(u64 token,u32 w,u32 h,u32 s) {
    assert((token==71 || token==72) && w==4 && h==1 && s==8);++resident_presents;return 1;
}
static const GcnllrNativeGxApi api={GCNLLR_NATIVE_GX_ABI,start,fifo,drain,status,NULL,stop,present};
static void cp_reg(u32 off,u32 value) {
    assert(gcn_native_graphics_write(&g,GCN_CP_BASE+off,2,value&0xFFFF));
    assert(gcn_native_graphics_write(&g,GCN_CP_BASE+off+2,2,value>>16));
}
int main(void) {
    assert(cpu_init(&cpu));gcn_native_graphics_init(&g,&cpu,pi);
    assert(gcn_native_graphics_start(&g,&api,"unused","unused",true));
    assert(!config.memory_epoch); /* portable/content comparison path */
    /* Exercise the actual register path with ignored high/low bits. Retail
     * GX initializes END to the last word, rather than the last burst. */
    assert(gcn_native_graphics_write(&g,0xCC00300C,4,0xFC00101F));
    assert(gcn_native_graphics_write(&g,0xCC003010,4,0xFC00103C));
    assert(gcn_native_graphics_write(&g,0xCC003014,4,0xFC00101F));
    assert(pi[3]==0x1000 && pi[4]==0x1020 && pi[5]==0x1000);
    u64 pointer=0;assert(gcn_native_graphics_read(&g,0xCC003010,4,&pointer) && pointer==0x1020);
    cp_reg(GCN_CP_FIFO_BASE_LO,0x1000);cp_reg(GCN_CP_FIFO_END_LO,0x1020);
    cp_reg(GCN_CP_FIFO_WPTR_LO,0x1000);cp_reg(GCN_CP_FIFO_RPTR_LO,0x1000);
    assert(gcn_native_graphics_write(&g,GCN_CP_BASE+GCN_CP_CTRL,2,0x11));
    assert(gcn_native_graphics_write(&g,GCN_PE_BASE+GCN_PE_CTRL,2,2));
    u8 bytes[32]={0x61,0x45,0,0,2};
    for(u32 i=0;i<sizeof(bytes);i++)
        assert(gcn_native_graphics_write(&g,0xCC008000,1,bytes[i]));
    assert(!memcmp(cpu.ram+0x1000,bytes,32));
    assert(pi[5]==0x1020 && gcn_cp_fifo_read_pointer(&g.cp)==0x1020);
    assert(gcn_cp_fifo_rw_distance(&g.cp)==0 && !g.pe.signal_finish_interrupt);
    assert(!submitted && gcn_native_graphics_drain(&g));
    assert(submitted==32 && !memcmp(received,bytes,32) && g.pe.signal_finish_interrupt);
    assert(gcn_native_graphics_write(&g,GCN_PE_BASE+GCN_PE_CTRL,2,10));
    assert(!g.pe.signal_finish_interrupt);
    /* Native 64-bit gather stores preserve all eight big-endian bytes. */
    for(u32 i=0;i<4;i++) assert(gcn_native_graphics_write(&g,0xCC008000,8,0x0102030405060708ull));
    const u8 expected[8]={1,2,3,4,5,6,7,8};
    for(u32 i=0;i<4;i++) assert(!memcmp(cpu.ram+0x1020+i*8,expected,8));
    assert(pi[5]==0x1000 && gcn_native_graphics_drain(&g) && submitted==64);
    /* The donor byte batch must retain the same partial gather, ring wraps,
     * guest RAM writes and renderer byte order as individual MMIO stores. */
    u8 payload[127],ring[64];for(u32 i=0;i<127;i++)payload[i]=(u8)(i^0x55u);
    assert(gcn_native_graphics_write(&g,0xCC008000,1,0x99));
    for(u32 i=0;i<127;i++)assert(gcn_native_graphics_write(&g,0xCC008000,1,payload[i]));
    assert(gcn_native_graphics_drain(&g) && submitted==192 && pi[5]==0x1000 && !g.gather_size);
    memcpy(ring,cpu.ram+0x1000,64);const u64 prior_bytes=g.bytes,prior_bursts=g.bursts;
    assert(gcn_native_graphics_write(&g,0xCC008000,1,0x99));
    assert(gcn_native_graphics_gather_bytes(&g,payload,17));
    assert(gcn_native_graphics_gather_bytes(&g,payload+17,31));
    assert(gcn_native_graphics_gather_bytes(&g,payload+48,79));
    assert(gcn_native_graphics_gather_bytes(&g,NULL,0));
    assert(gcn_native_graphics_drain(&g) && submitted==320 && pi[5]==0x1000 && !g.gather_size);
    assert(g.bytes-prior_bytes==128 && g.bursts-prior_bursts==4);
    assert(!memcmp(cpu.ram+0x1000,ring,64) && !memcmp(received+64,received+192,128));
    assert(gcn_cp_fifo_rw_distance(&g.cp)==0 && gcn_cp_fifo_read_pointer(&g.cp)==0x1000);
    assert(config.write_copy(config.user,0x80002000,expected,8,1,4,1,8));
    assert(!memcmp(cpu.ram+0x2000,expected,8) && g.xfb_generation==1);
    assert(gcn_native_graphics_present(&g,0x2000,4,1,8));
    assert(g.presented_generation==1);
    /* VI observes actual selected RAM, including writes which do not publish
     * another GX display-copy generation. A duplicate field still skips. */
    const unsigned eager_before=ram_presents;
    assert(gcn_native_graphics_present(&g,0x2000,4,1,8) && ram_presents==eager_before);
    cpu.ram[0x2002]=0x77;
    assert(gcn_native_graphics_present(&g,0x2000,4,1,8) && ram_presents==eager_before+1 && presented_byte==0x77);
    const u8 texture_bytes[8]={9,10,11,12,13,14,15,16};
    assert(config.write_copy(config.user,0x2000,texture_bytes,8,0,0,0,0));
    assert(gcn_native_graphics_present(&g,0x2000,4,1,8) && ram_presents==eager_before+2 && presented_byte==11);
    cpu.ram[0x2002]=0x33;mutate_present=true;
    assert(gcn_native_graphics_present(&g,0x2000,4,1,8) && presented_byte==0x33);
    assert(g.presented_generation+1==g.xfb_generation);
    assert(gcn_native_graphics_present(&g,0x2000,4,1,8) && presented_byte==0x44);
    u8 padded[24];memset(padded,0xCC,sizeof(padded));
    memcpy(padded,expected,8);memcpy(padded+12,expected,8);
    memset(cpu.ram+0x2100,0x33,sizeof(padded));
    assert(config.write_copy(config.user,0x80002100,padded,sizeof(padded),1,4,2,12));
    assert(!memcmp(cpu.ram+0x2100,expected,8) && !memcmp(cpu.ram+0x210C,expected,8));
    for(u32 i=0;i<4;i++)assert(cpu.ram[0x2108+i]==0x33 && cpu.ram[0x2114+i]==0x33);
    assert(gcn_native_graphics_present(&g,0x2100,4,2,12));
    const unsigned padded_before=ram_presents;
    cpu.ram[0x2108]=0x22; /* stride padding cannot alter visible pixels */
    assert(gcn_native_graphics_present(&g,0x2100,4,2,12) && ram_presents==padded_before);
    cpu.ram[0x210e]=0x66;
    assert(gcn_native_graphics_present(&g,0x2100,4,2,12) && ram_presents==padded_before+1);
    /* A completed-XFB provider services ordered copy effects and submits FIFO
     * bytes at VI without forcing unrelated translation to complete. The
     * ordinary provider above retains its full observation barrier. */
    GcnllrNativeGxApi cooperative=api;
    cooperative.capabilities=GCNLLR_NATIVE_GX_COMPLETED_SCANOUT;cooperative.service=service;
    g.renderer=&cooperative;const unsigned before_drains=drains,before_services=services;
    const u32 before_submitted=submitted;const u64 before_generation=g.xfb_generation;
    u8 queued[32]={0};assert(gcn_native_graphics_gather_bytes(&g,queued,sizeof(queued)));
    pending_copy=true;assert(gcn_native_graphics_present(&g,0x2000,4,1,8));
    assert(drains==before_drains && services==before_services+1);
    assert(submitted==before_submitted+32 && !pending_copy);
    assert(g.xfb_generation==before_generation+1 && g.presented_generation==g.xfb_generation);
    assert(!memcmp(cpu.ram+0x2000,expected,8));
    /* A replayed VI keeps FIFO/copy effects at the same boundary without
     * presenting or marking an image as shown to the host. */
    const unsigned replay_presents=ram_presents;
    const u64 replay_presented=g.presented_generation;
    assert(gcn_native_graphics_gather_bytes(&g,queued,sizeof(queued)));
    cpu.ram[0x2002]=0x77;pending_copy=true;
    assert(gcn_native_graphics_scanout_boundary(&g));
    assert(drains==before_drains && services==before_services+2);
    assert(submitted==before_submitted+64 && !pending_copy);
    assert(!memcmp(cpu.ram+0x2000,expected,8));
    assert(g.xfb_generation==before_generation+2 && g.presented_generation==replay_presented);
    assert(ram_presents==replay_presents);g.renderer=&api;
    assert(!config.write_copy(config.user,cpu.ram_size-4,expected,8,0,0,0,0) && g.failed);
    gcn_native_graphics_stop(&g);cpu_free(&cpu);
#ifdef _WIN32
    if(gcn_memory_watch_available()) {
        SYSTEM_INFO info;GetSystemInfo(&info);
        cpu.ram=VirtualAlloc(NULL,info.dwPageSize*3,MEM_RESERVE|MEM_COMMIT,PAGE_READWRITE);
        assert(cpu.ram);cpu.ram_size=info.dwPageSize*3;
        GcnMemoryWatch* watch=gcn_memory_watch_open(cpu.ram,cpu.ram_size);assert(watch);
        gcn_native_graphics_init(&g,&cpu,pi);g.memory_watch=watch;
        assert(gcn_native_graphics_start(&g,&api,"unused","unused",true) && config.memory_epoch);
        uint64_t before,after,copy_epoch;
        assert(config.memory_epoch(config.user,0x80000010u,8,&before));
        memcpy(cpu.ram+16,expected,8); /* actual native writer, no device hook */
        assert(config.memory_epoch(config.user,0xC0000010u,8,&after) && after>before);
        assert(config.write_copy(config.user,0x80000010u,bytes,8,0,0,0,0));
        assert(config.memory_epoch(config.user,16,8,&copy_epoch) && copy_epoch>after);
        assert(!memcmp(cpu.ram+16,bytes,8));
        gcn_native_graphics_stop(&g);assert(gcn_memory_watch_close(watch));
        assert(VirtualFree(cpu.ram,0,MEM_RELEASE));cpu.ram=NULL;
    }
#endif
    /* A deferred renderer teardown failure must remain terminal even when
     * the last frame/drain succeeded. RAM stays alive through worker join. */
    assert(cpu_init(&cpu));gcn_native_graphics_init(&g,&cpu,pi);
    stopped=false;assert(gcn_native_graphics_start(&g,&api,"unused","unused",true));
    stop_failure=true;gcn_native_graphics_stop(&g);assert(g.failed && !g.renderer);
    cpu_free(&cpu);
    /* Build-selected ownership preserves the eager caller bytes. Publication
     * precedes PE without mapping, VI can consume that exact generation, and
     * later CPU reads/writes preserve copied bytes before retiring the token. */
    assert(cpu_init(&cpu));gcn_native_graphics_init(&g,&cpu,pi);
    u8 pages[0x02000000u/4096u]={0};
    g.written=logical_write;g.written_user=&cpu;
    assert(gcn_native_graphics_residency(&g,pages,sizeof(pages)));
    GcnllrNativeGxApi resident_api=api;
    resident_api.capabilities=GCNLLR_NATIVE_GX_RESIDENT_COPY;
    resident_api.materialize_copy=materialize;resident_api.release_copy=release_copy;
    resident_api.present_copy=present_copy;stop_failure=false;stopped=false;
    assert(gcn_native_graphics_start(&g,&resident_api,"unused","unused",true));
    const GcnllrNativeGxCopy owned={71,0x5000,8,1,8,GCNLLR_NATIVE_GX_COPY_DISPLAY};
    memset(cpu.ram+0x5000,0xa5,8);
    assert(config.own_copy && config.pending_read && config.prepare_read);
    assert(config.own_copy(config.user,&owned));
    assert(g.copies==1 && g.xfb_generation==1 && !materializations && pages[5] && logical_writes==1);
    assert(cpu.ram[0x5000]==0xa5 && config.pending_read(config.user,0xc0005000,4));
    assert(gcn_native_graphics_present(&g,0x5000,4,1,8));
    assert(resident_presents==1 && !materializations);
    assert(config.prepare_read(config.user,0x5000,4));
    assert(materializations==1 && releases==1 && !pages[5]);
    assert(!memcmp(cpu.ram+0x5000,expected,8) && g.copies==1 && g.xfb_generation==1 && logical_writes==1);
    /* Reading a resident copy retires its owner. Later writes to those now
     * ordinary bytes still affect VI, including a second write after RAM
     * was already presented and no ownership page remains pending. */
    const unsigned observed_before=ram_presents;
    assert(gcn_native_graphics_prepare_memory(&g,0x5002,1,true));cpu.ram[0x5002]=0x88;
    assert(gcn_native_graphics_present(&g,0x5000,4,1,8) && ram_presents==observed_before+1 && presented_byte==0x88);
    assert(gcn_native_graphics_prepare_memory(&g,0x5002,1,true));cpu.ram[0x5002]=0x99;
    assert(gcn_native_graphics_present(&g,0x5000,4,1,8) && ram_presents==observed_before+2 && presented_byte==0x99);
    GcnllrNativeGxCopy next=owned;next.token=72;
    assert(config.own_copy(config.user,&next));
    assert(gcn_native_graphics_present(&g,0x5000,4,1,8) && resident_presents==2);
    const unsigned ram_before=ram_presents;
    assert(gcn_native_graphics_prepare_memory(&g,0x5003,1,true));
    cpu.ram[0x5003]=0xff;
    assert(materializations==2 && releases==2 && !pages[5]);
    assert(cpu.ram[0x5000]==1 && cpu.ram[0x5003]==0xff && cpu.ram[0x5007]==8);
    assert(g.copies==2 && g.xfb_generation==3 && logical_writes==2);
    assert(gcn_native_graphics_present(&g,0x5000,4,1,8) && ram_presents==ram_before+1);
    assert(resident_presents==2);
    assert(gcn_native_graphics_present(&g,0x5100,4,1,8) && ram_presents==ram_before+2);
    /* A tiled texture publication has the same logical memory effects but
     * is not a new XFB. Its observation is not another logical device write. */
    GcnllrNativeGxCopy texture=owned;texture.token=73;texture.flags=0;
    assert(config.own_copy(config.user,&texture));
    assert(g.copies==3 && g.xfb_generation==3 && logical_writes==3 && pages[5]);
    assert(config.prepare_read(config.user,0x5000,8));
    assert(materializations==3 && releases==3 && !pages[5]);
    assert(!memcmp(cpu.ram+0x5000,expected,8) && g.copies==3 && g.xfb_generation==3 && logical_writes==3);
    gcn_native_graphics_stop(&g);assert(!g.failed && !g.resident);cpu_free(&cpu);
#if GCNLLR_GX_ONE_COPY
    /* An active retail breakpoint has no idle bypass. Feed its previous
     * block to the native parser, then hold the next block in ordinary RAM
     * until the actual CP request releases the reader. */
    assert(cpu_init(&cpu));gcn_native_graphics_init(&g,&cpu,pi);
    memset(pages,0,sizeof(pages));submitted=0;
    assert(gcn_native_graphics_residency(&g,pages,sizeof(pages)));
    assert(gcn_native_graphics_start(&g,&resident_api,"unused","unused",true));
    assert(gcn_native_graphics_write(&g,0xCC00300C,4,0x5080));
    assert(gcn_native_graphics_write(&g,0xCC003010,4,0x50C0));
    assert(gcn_native_graphics_write(&g,0xCC003014,4,0x5080));
    cp_reg(GCN_CP_FIFO_BASE_LO,0x5080);cp_reg(GCN_CP_FIFO_END_LO,0x50C0);
    cp_reg(GCN_CP_FIFO_WPTR_LO,0x5080);cp_reg(GCN_CP_FIFO_RPTR_LO,0x5080);
    cp_reg(GCN_CP_FIFO_BP_LO,0x50A0);
    const u32 linked=GCN_CP_CTRL_GPREAD_ENABLE|GCN_CP_CTRL_GPLINK_ENABLE;
    assert(gcn_native_graphics_write(&g,GCN_CP_BASE+GCN_CP_CTRL,2,
        linked|GCN_CP_CTRL_BP_ENABLE|GCN_CP_CTRL_BP_INT));
    u8 commands[256];for(u32 i=0;i<sizeof(commands);++i)commands[i]=(u8)(i+31u);
    assert(gcn_native_graphics_gather_bytes(&g,commands,32));
    assert(g.direct_breakpoints==1 && g.direct_bytes==32 && submitted==32);
    assert(gcn_cp_at_breakpoint(&g.cp) && gcn_cp_fifo_rw_distance(&g.cp)==0);
    assert(config.own_copy(config.user,&owned));
    assert(pages[5]==(GCN_RESIDENT_PAGE_FLAG|GCN_GX_FIFO_PAGE_FLAG));
    assert(config.prepare_read(config.user,0x80005000,8));
    assert(pages[5]==GCN_GX_FIFO_PAGE_FLAG);
    assert(config.pending_read(config.user,0xC0005086,2));
    assert(!memcmp(received,commands,32) && memcmp(cpu.ram+0x5080,commands,32));
    assert(config.prepare_read(config.user,0xC0005086,2) && g.direct_observed_blocks==1);
    assert(!memcmp(cpu.ram+0x5080,commands,32));
    assert(gcn_native_graphics_gather_bytes(&g,commands+32,32));
    assert(g.direct_bytes==32 && submitted==32 && gcn_cp_fifo_rw_distance(&g.cp)==32);
    assert(!memcmp(cpu.ram+0x50A0,commands+32,32));
    assert(gcn_native_graphics_write(&g,GCN_CP_BASE+GCN_CP_CTRL,2,linked));
    assert(gcn_native_graphics_gather_bytes(&g,commands+64,192));
    assert(gcn_native_graphics_drain(&g));
    assert(g.direct_bytes==224 && submitted==256 && !memcmp(received,commands,256));
    assert(gcn_native_graphics_prepare_memory(&g,0x5080,96,false));
    assert(!memcmp(cpu.ram+0x5080,commands+192,96-32));
    assert(!memcmp(cpu.ram+0x50C0,commands+160,32));
    assert(!(pages[5]&GCN_GX_FIFO_PAGE_FLAG));
    gcn_native_graphics_stop(&g);assert(!g.failed && !g.resident);cpu_free(&cpu);
#endif

    /* Residency can be installed before the renderer tries to start. */
    assert(cpu_init(&cpu));gcn_native_graphics_init(&g,&cpu,pi);
    memset(pages,0,sizeof(pages));
    assert(gcn_native_graphics_residency(&g,pages,sizeof(pages)));
    GcnllrNativeGxApi unavailable=resident_api;
    unavailable.start=refuse_start;
    assert(!gcn_native_graphics_start(&g,&unavailable,"unused","unused",true));
    assert(start_refused && !g.renderer && g.resident);
    gcn_native_graphics_stop(&g);
    assert(!g.resident && !g.memory_guards);
    cpu_free(&cpu);

    puts("native GP/CP/PE: DMA bytes, FIFO wrap, delayed completion, 64-bit stores, copy bounds passed");
    return 0;
}
