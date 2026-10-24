/* SPDX-License-Identifier: MIT
 * TEV field layout follows Aurora GXSetTevOrder, MIT, Copyright (c) 2022
 * Luke Street. Guest binding, validation and effects are gcnllr work.
 */
#include "cpu/ipl_gx.h"
#include "cpu/aot_module.h"
#include "cpu/fifo_submit.h"
#include "memory/memory.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static u64 calls,texture_calls,su_calls,begin_calls;
static u8 identity[404];
static int bound;
static u32 be32(const u8* p) {return (u32)p[0]<<24|(u32)p[1]<<16|(u32)p[2]<<8|p[3];}
static u8* span(CPUState* c,u32 a,u32 n) {
    u32 available;
    if ((a&3u) || !gcn_mem_in_mem1(a,n)) return NULL;
    u8* p=gcn_mem_resolve(c,a,&available);return p && available>=n ? p : NULL;
}
int gcn_ipl_gx_tev_order(CPUState* c) {
    const u32 stage=c->gpr[3],coord=c->gpr[4],map=c->gpr[5],channel=c->gpr[6];
    if (c->exception || c->halted || stage>=16 || coord>255 || map>0x107 ||
        (channel>=9 && channel!=255) || !c->external_write) return 0;
    const u8* pointer=span(c,c->gpr[13]-32408u,4);
    if (!pointer) return 0;
    const u32 base=be32(pointer);u8* data=span(c,base,0x4F0);
    const u8* color=channel==255 ? NULL : span(c,0x813A7808u+channel*4,4);
    if (!data || (channel!=255 && (!color || be32(color)>7))) return 0;
    if ((pointer<data+0x4F0 && data<pointer+4) ||
        (color && color<data+0x4F0 && data<color+4)) return 0;
    const u32 hardware_channel=channel==255 ? 7 : be32(color);
    const unsigned shift=(stage&1u)*12u;
    const u32 image=(map&~0x100u)<8 ? map&~0x100u : 0;
    const u32 texcoord=coord<8 ? coord : 0;
    const int enabled=map!=255 && !(map&0x100);
    const u32 address=base+0xFCu+(stage/2)*4;
    u32 value=be32(data+address-base);
    value=(value&~(0x3FFu<<shift))|((image|(texcoord<<3)|(enabled<<6)|(hardware_channel<<7))<<shift);
    mem_write32_cia(c,base+0x498u+stage*4,map,0x8134D950u);
    mem_write32_cia(c,address,value,(stage&1) ? 0x8134DA10u : 0x8134DA9Cu);
    const u8 bytes[5]={0x61,value>>24,value>>16,value>>8,value};
    if(!gcn_fifo_try_submit(c,bytes,sizeof(bytes))) {
        mem_write8_cia(c,0xCC008000u,0x61,0x8134DAACu);
        mem_write32_cia(c,0xCC008000u,value,0x8134DAB4u);
    }
    mem_write32_cia(c,base+0x4ECu,be32(data+0x4EC)|1u,0x8134DAC0u);
    /* Retired instruction cost for the supported paths, checked against the
     * actual firmware. CR0 and XER[CA] are volatile but inexpensive to match. */
    c->cycles+=(stage&1 ? 62u : 60u)+((map&~0x100u)>=8u)+(coord>=8u)-(channel==255 ? 3u : 0u)-
        (map==255 ? 3u : (map&0x100) ? 1u : 0u);
    c->xer&=~0x20000000u;
    c->cr=(c->cr&0x0FFFFFFFu)|(((map!=255 && (map&0x100)) ? 4u : 2u)|(c->xer>>31))<<28;
    c->pc=c->lr&~3u;return 1;
}
static int separate(const u8* a,u32 n,const u8* b,u32 m) {return a+n<=b || b+m<=a;}
static void bp(CPUState* c,u32 value) {
    c->external_write(c,0xCC008000u,0x61,1);
    c->external_write(c,0xCC008000u,value,4);
}
static void bp_batch(CPUState* c,const u32* values,unsigned count) {
    u8 bytes[30];
    if(count<=6) {
        for(unsigned n=0;n<count;n++) {
            u8* p=bytes+n*5;const u32 v=values[n];
            p[0]=0x61;p[1]=v>>24;p[2]=v>>16;p[3]=v>>8;p[4]=v;
        }
        if(gcn_fifo_try_submit(c,bytes,count*5u)) return;
    }
    for(unsigned n=0;n<count;n++) bp(c,values[n]);
}
int gcn_ipl_gx_tex_load(CPUState* c) {
    const u32 object=c->gpr[3],map=c->gpr[4],sp=c->gpr[1];
    const u8* pointer=span(c,c->gpr[13]-32408u,4);
    u8* texture=span(c,object,32);const u8* stamps=span(c,c->gpr[13]-32400u,48);
    if(c->exception || c->halted || !pointer || !texture || !stamps || map>=8 ||
       !c->external_write || (sp&7u) || !gcn_mem_in_mem1(sp-72u,80)) return 0;
    const u32 base=be32(pointer);u8* data=span(c,base,0x4F0);
    const u32 format=be32(texture+20);const u8* stack=span(c,sp-72u,80);
    if(!data || !stack || be32(data+0x40C)!=0x81348034u || !(texture[31]&2u) ||
        (format>=8 && format<=10) || !separate(data,0x4F0,texture,32) ||
        !separate(data,0x4F0,pointer,4) || !separate(data,0x4F0,stamps,48) ||
        !separate(texture,32,stamps,48) || !separate(texture,32,pointer,4) ||
        !separate(stack,80,data,0x4F0) || !separate(stack,80,texture,32) ||
        !separate(stack,80,pointer,4) || !separate(stack,80,stamps,48)) return 0;
    const u32 counter=be32(data+0x2C4),region=0x204u+(counter&7u)*16u;
    static const u32 offsets[6]={0,4,8,0,4,12};
    u32 values[6];
    for(unsigned n=0;n<6;n++) {
        const u8* source=n==3 || n==4 ? data+region : texture;
        values[n]=((u32)stamps[n*8+map]<<24)|(be32(source+offsets[n])&0xFFFFFFu);
    }
    mem_write32(c,base+0x2C4,counter+1u);
    for(unsigned n=0;n<6;n++) {
        const u32 address=n==3 || n==4 ? base+region+offsets[n] : object+offsets[n];
        mem_write32(c,address,values[n]);
    }
    bp_batch(c,values,6);
    mem_write32(c,base+0x458u+map*4,values[2]);
    mem_write32(c,base+0x478u+map*4,values[0]);
    mem_write32(c,base+0x4ECu,be32(data+0x4EC)|1u);
    c->cr=(c->cr&0x0FFFFFFFu)|((4u|(c->xer>>31))<<28);
    c->cycles+=139;c->pc=c->lr&~3u;return 1;
}
static void su_coordinate(CPUState* c,u32 base,u8* data,u32 map,u32 coordinate) {
    const u32 image=be32(data+0x458+map*4),mode=be32(data+0x478+map*4);
    const u32 s=(be32(data+0xB4+coordinate*4)&0xFFFE0000u)|(image&1023u)|((mode&3u)==1 ? 0x10000u:0);
    const u32 t=(be32(data+0xD4+coordinate*4)&0xFFFE0000u)|((image>>10)&1023u)|(((mode>>2)&3u)==1 ? 0x10000u:0);
    mem_write32(c,base+0xB4+coordinate*4,s);mem_write32(c,base+0xD4+coordinate*4,t);
    const u32 values[2]={s,t};bp_batch(c,values,2);
    c->xer=(c->xer&~0x20000000u)|((mode&3u)<=1 ? 0x20000000u:0);
}
int gcn_ipl_gx_su(CPUState* c) {
    const u8* pointer=span(c,c->gpr[13]-32408u,4);
    const u32 sp=c->gpr[1];
    if(c->exception || c->halted || !pointer || !c->external_write || (sp&7u) || !gcn_mem_in_mem1(sp-40u,48)) return 0;
    const u32 base=be32(pointer);u8* data=span(c,base,0x4F0);
    const u8* stack=span(c,sp-40u,48);
    if(!data || !stack || !separate(pointer,4,data,0x4F0) ||
        !separate(stack,48,data,0x4F0) || !separate(stack,48,pointer,4)) return 0;
    const u32 manual=be32(data+0x4D8),mode=be32(data+0x200),ind=(mode>>16)&7u,tev=((mode>>10)&15u)+1u;
    if(ind>4) return 0;
    /* Validate the complete batch before changing GXData or submitting bytes. */
    for(u32 n=0;n<tev;n++) {
        const u32 map=be32(data+0x498+n*4)&~0x100u;
        if(map!=255 && map>=8) return 0;
    }
    u32 cycles=34;
    if(manual!=255) {
        static const u32 ind_cost[4]={10,11,7,10};
        cycles=47;
        const u32 indirect=be32(data+0x11C);
        for(u32 n=0;n<ind;n++) {
            const u32 map=(indirect>>(n*6))&7u,coord=(indirect>>(n*6+3))&7u;
            const int skip=(manual&(1u<<coord))!=0;
            cycles+=ind_cost[n]+(skip ? 6u : 9u+49u)+3u;
            if(!skip) su_coordinate(c,base,data,map,coord);
        }
        for(u32 n=0;n<tev;n++) {
            const u32 map=be32(data+0x498+n*4)&~0x100u;
            const u32 coord=(be32(data+0xFC+(n/2)*4)>>(n&1u ? 15:3))&7u;
            const int skip=(manual&(1u<<coord))!=0;
            cycles+=(map==255 ? 15u : skip ? 20u : 23u+49u)+(n&1u)+2u;
            if(map!=255 && !skip) su_coordinate(c,base,data,map,coord);
        }
    }
    c->cycles+=cycles;c->pc=c->lr&~3u;
    c->cr=(c->cr&0x0FFFFFFFu)|((2u|(c->xer>>31))<<28);return 1;
}
typedef struct {u32 pc,size;u64 hash;u8 bytes[412];int bound;} Code;
static Code texture_code[]={
    {0x8134C924u,84,0x32B553C8C5E24578ull,{0},0},
    {0x8134C788u,412,0x3BC092070ADC2D30ull,{0},0},
    {0x81348034u,124,0x085E2259D64814FEull,{0},0},
    {0x8134C780u,8,0x41ADE383FA97F0D6ull,{0},0}};
static Code su_code[]={
    {0x8134CCF8u,364,0x35C270F0FF482E10ull,{0},0},
    {0x8134CC34u,196,0xCBCE101C58852745ull,{0},0}};
static Code begin_code[]={{0x8134B1B8u,200,0x7F69686515610CB8ull,{0},0}};
static int bound_codes(CPUState* c,Code* bindings,unsigned count) {
    for(unsigned n=0;n<count;n++) {
        Code* b=bindings+n;const u8* code=span(c,b->pc,b->size);if(!code) return 0;
        if(b->bound) {if(memcmp(code,b->bytes,b->size)) return 0;}
        else {if(gcn_aot_fnv1a64(code,b->size)!=b->hash) return 0;memcpy(b->bytes,code,b->size);b->bound=1;}
    }
    return 1;
}
static int begin(CPUState* c) {
    const u32 sp=c->gpr[1],primitive=c->gpr[3],format=c->gpr[4],count=c->gpr[5];
    const u8* pointer=span(c,c->gpr[13]-32408u,4),*stack=span(c,sp-80u,88);
    if(c->exception || c->halted || !pointer || !stack || (sp&7u) ||
       primitive>255 || format>7 || count>65535 || !c->external_write) return 0;
    const u32 base=be32(pointer);u8* data=span(c,base,0x4F0);
    if(!data || !separate(stack,88,data,0x4F0) || !separate(stack,88,pointer,4) ||
       !separate(pointer,4,data,0x4F0)) return 0;
    const u32 dirty=be32(data+0x4EC);
    if(dirty>1) return 0; // Other dirty groups retain the original native call.
    if(dirty) {
        if(!bound_codes(c,su_code,2)) return 0;
        c->gpr[1]=sp-40u;
        const int ok=gcn_ipl_gx_su(c);
        c->gpr[1]=sp;
        if(!ok) return 0;
        mem_write32(c,base+0x4EC,0);
    }
    const u8 command[3]={primitive|format,count>>8,count};
    if(!gcn_fifo_try_submit(c,command,sizeof(command))) {
        c->external_write(c,0xCC008000u,primitive|format,1);
        c->external_write(c,0xCC008000u,count,2);
    }
    c->cr=(c->cr&0x0FFFFFFFu)|((2u|(c->xer>>31))<<28);
    c->cycles+=dirty ? 47u:25u;c->pc=c->lr&~3u;
    return 1;
}
static void report(void) {fprintf(stderr,"[native-ipl-gx] tev_order=%llu texture_load=%llu su_batches=%llu begin=%llu\n",(unsigned long long)calls,(unsigned long long)texture_calls,(unsigned long long)su_calls,(unsigned long long)begin_calls);}
int gcn_ipl_gx(CPUState* c) {
    if(c->pc==0x8134B1B8u) {
        if(!bound_codes(c,begin_code,1) || !begin(c)) return 0;
        if(!(calls+texture_calls+su_calls+begin_calls)) atexit(report);
        ++begin_calls;return 1;
    }
    if(c->pc==0x8134C924u || c->pc==0x8134CCF8u) {
        const int texture=c->pc==0x8134C924u;
        if(!bound_codes(c,texture ? texture_code:su_code,texture ? 4:2) ||
            !(texture ? gcn_ipl_gx_tex_load(c):gcn_ipl_gx_su(c))) return 0;
        if(!(calls+texture_calls+su_calls+begin_calls)) atexit(report);
        if(texture) ++texture_calls;else ++su_calls;
        return 1;
    }
    if (c->pc!=0x8134D934u) return 0;
    const u8* code=span(c,c->pc,sizeof(identity));if (!code) return 0;
    if (bound) {if (memcmp(code,identity,sizeof(identity))) return 0;}
    else {
        if (gcn_aot_fnv1a64(code,sizeof(identity))!=0x48E6EB0B52061F9Full) return 0;
        memcpy(identity,code,sizeof(identity));bound=1;
    }
    if (!gcn_ipl_gx_tev_order(c)) return 0;
    if (!(calls+texture_calls+su_calls+begin_calls)) atexit(report);
    ++calls;
    return 1;
}
