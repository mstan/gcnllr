/* SPDX-License-Identifier: MIT
 * Real build-selected engine and donor AID primitive; the platform sink is a
 * recording fixture. No game/CPU executor, speaker output or user save input.
 */
#include "gcnllr/native_audio.h"
#include "gxruntime/platform.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
typedef struct {
    uint8_t* mem;uint8_t* aram;uint8_t rom[8192],coef[4096];
    unsigned reads,writes,frames,rate_changes;
    uint32_t rate;uint64_t time;
    bool ai_irq,dsp_irq;
    s16 samples[16];
} Fixture;
static Fixture* sink;
void dol_platform_audio_set_sample_rate(u32 rate) {sink->rate=rate;++sink->rate_changes;}
void dol_platform_audio_push(const s16* samples,u32 frames) {
    assert(frames==8);sink->frames+=frames;memcpy(sink->samples,samples,sizeof(sink->samples));
}
static bool prepare(void* user,uint32_t at,uint32_t size,bool writing) {
    Fixture* f=user;assert(at<=0x1800000u && size<=0x1800000u-at);
    if(!writing)++f->reads;
    return true;
}
static bool written(void* user,uint32_t at,uint32_t size) {
    Fixture* f=user;
    for(uint32_t i=0;i<size;i++)assert(f->mem[at+i]==0x66);
    ++f->writes;return true;
}
static uint64_t timebase(void* user) {return ((Fixture*)user)->time;}
static void irq(void* user,uint32_t cause,bool level) {
    Fixture* f=user;assert(cause==0x20u || cause==0x40u);
    if(cause==0x20u)f->ai_irq=level;else f->dsp_irq=level;
}
static void write_reg(GcnNativeAudio* a,uint32_t offset,uint16_t value) {
    assert(gcn_native_audio_write(a,0xcc005000u+offset,2,value));
    assert(!gcn_native_audio_stats(a).failed);
}
static uint16_t read_reg(GcnNativeAudio* a,uint32_t offset) {
    uint64_t v=0;assert(gcn_native_audio_read(a,0xcc005000u+offset,2,&v));
    assert(!gcn_native_audio_stats(a).failed);return (uint16_t)v;
}
static void advance(GcnNativeAudio* a,uint64_t cycles) {assert(gcn_native_audio_advance(a,cycles));}
static void aram(GcnNativeAudio* a,uint32_t main,uint32_t aux,uint32_t n,bool to_main) {
    write_reg(a,0x20,(uint16_t)(main>>16));write_reg(a,0x22,(uint16_t)main);
    write_reg(a,0x24,(uint16_t)(aux>>16));write_reg(a,0x26,(uint16_t)aux);
    write_reg(a,0x28,(uint16_t)((n>>16)|(to_main?0x8000u:0u)));write_reg(a,0x2a,(uint16_t)n);
}
static void ai(GcnNativeAudio* a,uint32_t offset,uint32_t value) {
    assert(gcn_native_audio_write(a,0xcc006c00u+offset,4,value));
}
static uint32_t read_ai(GcnNativeAudio* a,uint32_t offset) {
    uint64_t value=0;assert(gcn_native_audio_read(a,0xcc006c00u+offset,4,&value));return (uint32_t)value;
}
static void load(const char* name,uint8_t* bytes,size_t size) {
    FILE* f=fopen(name,"rb");assert(f);assert(fread(bytes,1,size,f)==size && fgetc(f)==EOF);assert(!fclose(f));
}
int main(int argc,char** argv) {
    assert(argc==3);Fixture f={0};sink=&f;
    f.mem=malloc(0x1800000u);f.aram=calloc(1,0x1000000u);assert(f.mem && f.aram);memset(f.mem,0x66,0x1800000u);
    load(argv[1],f.rom,sizeof(f.rom));load(argv[2],f.coef,sizeof(f.coef));
    GcnNativeAudioConfig config={0};config.engine=(GcnDspEngineConfig){f.mem,0x1800000u,f.aram,0x1000000u,
        f.rom,sizeof(f.rom),f.coef,sizeof(f.coef),&f,prepare,written,timebase,NULL};config.irq=irq;
    GcnNativeAudio* a=gcn_native_audio_create(&config);assert(a);
    assert(read_reg(a,0x16)==1 && read_reg(a,0x1a)==156);
    write_reg(a,0x16,0);assert(read_reg(a,0x16)==1);
    write_reg(a,0x12,0xffff);assert(read_reg(a,0x12)==0x7f);write_reg(a,0x12,4);
    write_reg(a,0x1a,0xffff);assert(read_reg(a,0x1a)==0x7ff);
    write_reg(a,0xA,0x800);advance(a,60000);
    uint64_t boot=0;assert(gcn_native_audio_read(a,0xcc005004u,4,&boot) && boot==0x8071feedu);
    assert(!(read_reg(a,4)&0x8000u));
    for(unsigned i=0;i<64;i++)f.mem[0x1000+i]=(uint8_t)(0xa5u^i);
    write_reg(a,0xA,0x840);aram(a,0x1000,0,32,false);
    assert(!memcmp(f.mem+0x1000,f.aram,32) && !memcmp(f.mem+0x1000,f.aram+0x400000,32));
    assert(read_reg(a,0x22)==0x1020 && read_reg(a,0x26)==32 && read_reg(a,0x2a)==0);
    assert((read_reg(a,0xA)&0x220u)==0x200u && !f.dsp_irq);
    advance(a,245);assert((read_reg(a,0xA)&0x220u)==0x200u);
    advance(a,1);assert((read_reg(a,0xA)&0x220u)==0x20u && f.dsp_irq);write_reg(a,0xA,0x860);
    assert(!f.dsp_irq);aram(a,0x2000,0,32,true);
    assert(f.writes==1 && !memcmp(f.mem+0x2000,f.aram,32));advance(a,246);write_reg(a,0xA,0x860);
    aram(a,0x1000,0xffffe0,64,false);
    assert(!memcmp(f.aram+0xffffe0,f.mem+0x1000,32) && !memcmp(f.aram,f.mem+0x1020,32));
    assert(!memcmp(f.aram+0x400000,f.mem+0x1000,32));advance(a,492);write_reg(a,0xA,0x860);
    // HSP None preserves MEM1 and ARAM; it still consumes registers/time.
    memset(f.mem+0x2000,0x5a,32);const unsigned before_reads=f.reads,before_writes=f.writes;
    aram(a,0x2000,0x1000000,32,true);
    for(unsigned i=0;i<32;i++)assert(f.mem[0x2000+i]==0x5a);
    assert(f.reads==before_reads && f.writes==before_writes && read_reg(a,0x26)==32 && read_reg(a,0x24)==0x100);
    advance(a,246);write_reg(a,0xA,0x8a8); // clear masked causes before AID
    for(unsigned i=0;i<16;i++) {
        const unsigned at=0x2000+i*4;f.mem[at]=0x11;f.mem[at+1]=(uint8_t)i;
        f.mem[at+2]=0x22;f.mem[at+3]=(uint8_t)i;
    }
    write_reg(a,0x30,0);write_reg(a,0x32,0x2000);write_reg(a,0xA,0x810);write_reg(a,0x36,0x8002);
    advance(a,199);assert(!(read_reg(a,0xA)&8u) && !f.frames);
    advance(a,1);assert((read_reg(a,0xA)&8u) && f.dsp_irq);write_reg(a,0xA,0x818);
    advance(a,121300);assert(f.frames==8 && read_reg(a,0x3a)==0);
    for(unsigned i=0;i<8;i++)assert(f.samples[2*i]==(s16)(0x2200+i) && f.samples[2*i+1]==(s16)(0x1100+i));
    // DSP reset disables AID; retained scheduled IRQs do not deliver PCM.
    write_reg(a,0xA,0x801);assert(read_reg(a,0x36)==0 && read_reg(a,0x3a)==0);
    advance(a,243000);assert(f.frames==8);
    write_reg(a,0xA,0x818);write_reg(a,0x36,0x8001);advance(a,50);
    write_reg(a,0x36,0);write_reg(a,0x36,0x8001);advance(a,150);
    assert(read_reg(a,0xA)&8u);write_reg(a,0xA,0x818);
    advance(a,49);assert(!(read_reg(a,0xA)&8u));advance(a,1);assert(read_reg(a,0xA)&8u);
    write_reg(a,0x36,0);write_reg(a,0xA,0x818);
    ai(a,8,0);ai(a,12,1);ai(a,0,0x47);advance(a,10124);assert(!f.ai_irq && !f.dsp_irq);
    advance(a,1);assert(f.ai_irq && !f.dsp_irq && read_ai(a,8)==1);ai(a,0,0x4f);assert(!f.ai_irq);
    ai(a,0,7);assert(f.rate==48000 && f.rate_changes==1);write_reg(a,0x36,0x8001);
    advance(a,80999);assert(f.frames==8);advance(a,1);assert(f.frames==16);
    write_reg(a,0x36,0);ai(a,0,0x47);assert(f.rate==32000 && f.rate_changes==2);
    // Invalid PCM reads must terminate the device, not masquerade as "not due"
    // or an unhandled MMIO address. Subsequent stores cannot mutate AI state.
    write_reg(a,0x30,0x180);write_reg(a,0x32,0);write_reg(a,0x36,0x8001);
    assert(!gcn_native_audio_advance(a,121500));const uint32_t counter=read_ai(a,8);ai(a,8,0xfeedface);
    assert(read_ai(a,8)==counter && f.frames==16);
    uint64_t value=1;assert(gcn_native_audio_read(a,0xcc00500a,2,&value) && value==0);
    GcnNativeAudioStats s=gcn_native_audio_stats(a);assert(s.failed && !s.dsp.interpreter_instructions && !s.dsp.misses);
    assert(s.dsp_cycle_budget==s.cpu_cycles/6u && s.engine_updates>0 && s.aram_transfers==4);
    if(s.dsp.provider==2)assert(s.dsp.native_instructions>0 && s.dsp.bindings>0);else assert(s.dsp.provider==1);
    printf("Common audio provider=%u native=%llu CPU/6=%llu PCM=%u: ROM mail, ARAM effects/timing/mirror/HSP, AID reset/events, AI IRQ/rates and terminal PCM rejection passed\n",
        s.dsp.provider,(unsigned long long)s.dsp.native_instructions,(unsigned long long)s.dsp_cycle_budget,f.frames);
    gcn_native_audio_destroy(a);free(f.aram);free(f.mem);return 0;
}
