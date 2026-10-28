/* SPDX-License-Identifier: MIT
 * Sampler field computation follows Aurora GXInitTexObjLOD, MIT,
 * Copyright (c) 2022 Luke Street. Guest ownership, ABI and timing are gcnllr.
 * The surrounding caller verifies the original complete SDK code identity.
 */
#include "compat.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static u32 load32(const u8* p){return (u32)p[0]<<24|(u32)p[1]<<16|(u32)p[2]<<8|p[3];}
static void store32(u8* p,u32 value){p[0]=value>>24;p[1]=value>>16;p[2]=value>>8;p[3]=value;}
static bool separate(u32 a,u32 n,u32 b,u32 m){a&=0x1fffffffu;b&=0x1fffffffu;return (u64)a+n<=b || (u64)b+m<=a;}
static u8* output(CPUState* c,u32 a,u32 n){
    const u32 p=a&0x1fffffffu;
    return c->ram && gcn_mem_in_mem1(a,n) && p<=c->ram_size && n<=c->ram_size-p?c->ram+p:NULL;
}
static void lfs(CPUState* c,unsigned reg,float value){c->fpr[reg]=value;c->ps1[reg]=value;}
static u32 converted(CPUState* c,unsigned reg){u64 bits;memcpy(&bits,c->fpr+reg,8);return (u32)bits;}
static u64 sampler_calls;
static void report(void){fprintf(stderr,"[firmware-texture-sampler] provider=native calls=%llu\n",(unsigned long long)sampler_calls);}
bool gcn_ipl_texture_sampler(CPUState* c) {
    if(!c || c->exception || g_ppc_guest_aliases_overlap_mem1 ||
       !(c->msr&0x2000u) || (c->fpscr&0xfbu))return false;
    const u32 address=c->gpr[3],sp=c->gpr[1],constants=c->gpr[2]-31080u;
    const u32 table=c->gpr[13]-32344u+c->gpr[4];
    if((address&3u) || (sp&7u) || c->gpr[4]>=6 || c->gpr[6]>1 || c->gpr[8]>2 ||
       !output(c,sp-56u,56) || !separate(address,8,sp-56u,56) ||
       !separate(address,8,constants,40) || !separate(address,8,table,1) ||
       !separate(sp-56u,56,constants,40) || !separate(sp-56u,56,table,1))return false;
    for(unsigned r=1;r<=3;++r) {
        const double value=c->fpr[r];
        if(!isfinite(value) || value!=(double)(float)value ||
           (value!=0.0 && fabs(value)<0x1p-126))return false;
    }
    s64 room=c->cycle_budget+c->downcount;
    if(c->cycle_deadline_budget>0 && c->cycle_deadline_budget+c->downcount<room)
        room=c->cycle_deadline_budget+c->downcount;
    if(c->cycle_budget<=0 || room<93)return false;
    u8* object=gcn_ipl_span(c,address,8);
    const u8* data=gcn_ipl_span(c,constants,40),*filter=gcn_ipl_span(c,table,1);
    if(!object || !data || !filter || *filter>7)return false;
    /* Modified SDK constants use the original native instruction path. */
    if(load32(data)!=0x41800000u || load32(data+16)!=0xc0800000u ||
       load32(data+20)!=0x40800000u || load32(data+24)!=0x407f5c29u ||
       load32(data+28)!=0x42000000u || load32(data+32)!=0 || load32(data+36)!=0x41200000u)return false;
    const bool bias_low=c->fpr[3]<-4.0,bias_high=c->fpr[3]>=4.0;
    const bool min_low=c->fpr[1]<0.0,min_high=c->fpr[1]>10.0;
    const bool max_low=c->fpr[2]<0.0,max_high=c->fpr[2]>10.0;
    const bool mag=c->gpr[5]==1,edge=(c->gpr[7]&255u)!=0;
    const u32 cost=76+(bias_low?2:4+bias_high)+(mag?2:1)+(edge?2:1)+
        (min_low?2:3+min_high)+(max_low?2:3+max_high);
    /* The three native FP operations keep FPSCR, FPR and paired-register
     * results exact. No opcode fetch, decoder or interpreter dispatch occurs. */
    lfs(c,0,-4.f);ppc_fcmp(c,0,c->fpr[3],c->fpr[0],true);
    if(bias_low)c->fpr[3]=c->fpr[0];
    else {lfs(c,0,4.f);ppc_fcmp(c,0,c->fpr[3],c->fpr[0],true);
        if(bias_high){u32 bits=0x407f5c29u;float limit;memcpy(&limit,&bits,4);lfs(c,3,limit);}}
    lfs(c,0,32.f);ppc_fmuls(c,0,0,3);ppc_fctiw_op(c,0,0,true);
    const u32 bias=converted(c,0);
    u32 mode0=(load32(object)&~(255u<<9))|((bias&255u)<<9);
    c->gpr[9]=mode0;
    mode0=(mode0&~16u)|(mag?16u:0);c->gpr[7]=mode0;
    mode0=(mode0&~(7u<<5))|((u32)*filter<<5);
    mode0=(mode0&~256u)|(edge?0:256u);
    mode0&=~((1u<<17)|(1u<<18)|(3u<<19));c->gpr[5]=mode0;
    mode0|=c->gpr[8]<<19;mode0=(mode0&~(1u<<21))|(c->gpr[6]<<21);
    lfs(c,0,0.f);ppc_fcmp(c,0,c->fpr[1],c->fpr[0],true);
    if(min_low)c->fpr[1]=c->fpr[0];
    else {lfs(c,0,10.f);ppc_fcmp(c,0,c->fpr[1],c->fpr[0],true);if(min_high)c->fpr[1]=c->fpr[0];}
    lfs(c,3,16.f);lfs(c,0,0.f);ppc_fmuls(c,1,3,1);
    ppc_fcmp(c,0,c->fpr[2],c->fpr[0],true);ppc_fctiw_op(c,1,1,true);
    const u32 minimum=converted(c,1);
    if(max_low)c->fpr[2]=c->fpr[0];
    else {lfs(c,0,10.f);ppc_fcmp(c,0,c->fpr[2],c->fpr[0],true);if(max_high)c->fpr[2]=c->fpr[0];}
    lfs(c,0,16.f);ppc_fmuls(c,0,0,2);ppc_fctiw_op(c,0,0,true);
    const u32 maximum=converted(c,0);
    const u32 mode1=(load32(object+4)&~65535u)|(minimum&255u)|((maximum&255u)<<8);
    c->gpr[0]=maximum;c->gpr[4]=mode1;
    u8 words[8],backchain[4],temporary[8];store32(words,mode0);store32(words+4,mode1);store32(backchain,sp);
    u64 bits;memcpy(&bits,c->fpr,8);store32(temporary,(u32)(bits>>32));store32(temporary+4,(u32)bits);
    gcn_ipl_publish(c,sp-56u,output(c,sp-56u,4),backchain,4);
    gcn_ipl_publish(c,address,object,words,8);
    gcn_ipl_publish(c,sp-8u,output(c,sp-8u,8),temporary,8);
    c->downcount-=cost;c->cycle_observation_suffix=0;c->pc=c->lr&~3u;
    if(!sampler_calls++)atexit(report);
    return true;
}
