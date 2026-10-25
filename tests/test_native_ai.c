/* SPDX-License-Identifier: MIT
 * Differential word-register/clock checks against the maintained independent
 * floor ai.c, plus byte-mask/W1C and exact deadline boundary regressions.
 */
#include "gcnllr/native_ai.h"
#include "ai/ai.h"
#include <assert.h>
#include <stdio.h>
static uint32_t random_state=0x7b21ed19u;
static uint32_t random32(void) {
    random_state^=random_state<<13;random_state^=random_state>>17;
    return random_state^=random_state<<5;
}
typedef struct {unsigned calls;int level;} Irq;
static void floor_irq(void* user,int level) {Irq* i=user;++i->calls;i->level=level;}
static void native_irq(void* user,bool level) {floor_irq(user,level);}
static void check(const GcnNativeAi* n,GcnAi* floor,const Irq* a,const Irq* b) {
    for(uint32_t off=0;off<32;off+=4) {
        uint64_t value;assert(gcn_native_ai_read(n,off,4,&value));
        assert(value==gcn_ai_read(floor,NULL,GCN_AI_BASE+off,4));
    }
    assert(a->calls==b->calls && a->level==b->level);
}
static uint32_t get(const GcnNativeAi* ai,uint32_t off) {
    uint64_t value;assert(gcn_native_ai_read(ai,off,4,&value));return (uint32_t)value;
}
int main(void) {
    GcnAi floor;GcnNativeAi n;Irq a={0},b={0};
    gcn_ai_init(&floor);gcn_ai_set_irq(&floor,floor_irq,&a);gcn_native_ai_init(&n,native_irq,&b);
    check(&n,&floor,&a,&b);
    for(unsigned i=0;i<20000;i++) {
        const uint32_t choice=random32()%5;
        if(choice<2) {
            const uint32_t cycles=random32()%100000;
            gcn_ai_tick(cycles);gcn_native_ai_advance(&n,cycles);
        }else {
            const uint32_t off=(random32()%4)*4;
            uint32_t value=random32();
            if(off==12 && (i%3)==0)value=floor.sample_counter+(random32()%8)+1;
            if(off==8 && (i%3)==0)value=UINT32_MAX-(random32()%4);
            gcn_ai_write(&floor,NULL,GCN_AI_BASE+off,value,4);
            assert(gcn_native_ai_write(&n,off,4,value));
        }
        check(&n,&floor,&a,&b);
    }
    // Exact integer CPU-cycle deadline, independent of partitioning, and
    // latched IRQ plus W1C. Setting AIIT equal to the current counter waits
    // for wraparound rather than immediately re-firing a just-acked IRQ.
    gcn_native_ai_init(&n,native_irq,&b);
    assert(gcn_native_ai_write(&n,8,4,100) && gcn_native_ai_write(&n,12,4,103));
    assert(gcn_native_ai_write(&n,0,4,0x47));assert(gcn_native_ai_deadline(&n)==30375);
    gcn_native_ai_advance(&n,30374);assert(get(&n,8)==102 && !b.level && gcn_native_ai_deadline(&n)==1);
    gcn_native_ai_advance(&n,1);assert(get(&n,8)==103 && b.level && gcn_native_ai_deadline(&n)==UINT64_MAX);
    // Writing unrelated high bytes cannot acknowledge a low-byte W1C bit.
    assert(gcn_native_ai_write(&n,0,1,0xff));assert(b.level && (get(&n,0)&8));
    assert(gcn_native_ai_write(&n,3,1,0x4f));assert(!b.level && !(get(&n,0)&8));
    assert(gcn_native_ai_deadline(&n)==(UINT64_C(1)<<32)*10125u);
    assert(gcn_native_ai_write(&n,3,1,0x67));assert(get(&n,8)==0 && !(get(&n,0)&32));
    // 32 kHz carries the half-cycle: two samples take 30375 cycles exactly.
    assert(gcn_native_ai_write(&n,12,4,1) && gcn_native_ai_write(&n,3,1,0x45));
    assert(gcn_native_ai_deadline(&n)==15188);gcn_native_ai_advance(&n,15187);assert(get(&n,8)==0);
    gcn_native_ai_advance(&n,1);assert(get(&n,8)==1);gcn_native_ai_advance(&n,15187);assert(get(&n,8)==2);
    assert(gcn_native_ai_dma_rate(&n)==32000);assert(gcn_native_ai_write(&n,3,1,0x05));assert(gcn_native_ai_dma_rate(&n)==48000);
    uint64_t ignored;assert(!gcn_native_ai_read(&n,31,2,&ignored));assert(!gcn_native_ai_write(&n,0,3,0));
    puts("AI: 20000 independent floor comparisons, wrap/IRQ/W1C, partial writes and exact 32/48 kHz deadlines passed");
}
