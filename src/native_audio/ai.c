/* SPDX-License-Identifier: GPL-3.0-or-later
 * Device-only port of third_party/lle/runtime/src/ai.c (Dolphin AI semantics).
 * No CPU executor, calls-counted clock, global machine or presentation state.
 * This common floor remains active with both native DSP engine providers.
 */
#include "gcnllr/native_ai.h"
#include <string.h>
enum { PLAY=1,RATE=2,MASK=4,INTERRUPT=8,VALID=16,RESET=32,DMA_RATE=64 };
static void publish(GcnNativeAi* ai) {
    if(ai->irq)ai->irq(ai->user,(ai->control&INTERRUPT) && (ai->control&MASK));
}
void gcn_native_ai_init(GcnNativeAi* ai,GcnNativeAiIrq irq,void* user) {
    memset(ai,0,sizeof(*ai));ai->control=RATE|DMA_RATE;ai->irq=irq;ai->user=user;
}
static uint32_t word(const GcnNativeAi* ai,uint32_t offset) {
    switch(offset) {
    case 0:return ai->control;case 4:return ai->volume;
    case 8:return ai->counter;case 12:return ai->timing;default:return 0;
    }
}
static bool span(uint32_t offset,uint8_t size) {
    return (size==1 || size==2 || size==4 || size==8) && offset<=32u && size<=32u-offset;
}
bool gcn_native_ai_read(const GcnNativeAi* ai,uint32_t offset,uint8_t size,uint64_t* out) {
    if(!ai || !out || !span(offset,size))return false;
    uint64_t value=0;
    for(uint32_t i=0;i<size;i++) {
        const uint32_t at=offset+i;
        value=(value<<8)|((word(ai,at&~3u)>>(24u-(at&3u)*8u))&255u);
    }
    *out=value;return true;
}
static void write_word(GcnNativeAi* ai,uint32_t offset,uint32_t value,uint32_t mask) {
    switch(offset) {
    case 0: {
        const uint32_t writable=(PLAY|RATE|MASK|VALID|DMA_RATE)&mask;
        uint32_t next=(ai->control&~writable)|(value&writable);
        if(value&mask&INTERRUPT)next&=~INTERRUPT;
        if((next^ai->control)&PLAY)ai->phase_x2=0;
        if(value&mask&RESET) {ai->counter=0;ai->phase_x2=0;}
        ai->control=next;publish(ai);break;
    }
    case 4:ai->volume=(ai->volume&~mask)|(value&mask);break;
    case 8:ai->counter=(ai->counter&~mask)|(value&mask);ai->phase_x2=0;break;
    case 12:ai->timing=(ai->timing&~mask)|(value&mask);break;
    default:break;
    }
}
bool gcn_native_ai_write(GcnNativeAi* ai,uint32_t offset,uint8_t size,uint64_t value) {
    if(!ai || !span(offset,size))return false;
    for(uint32_t i=0;i<size;) {
        const uint32_t base=(offset+i)&~3u;
        uint32_t bits=0,mask=0;
        do {
            const uint32_t shift=24u-((offset+i)&3u)*8u;
            bits|=(uint32_t)((value>>((size-1u-i)*8u))&255u)<<shift;
            mask|=255u<<shift;++i;
        }while(i<size && ((offset+i)&~3u)==base);
        // Preserve W1C/trigger bits unless their own byte was actually written.
        write_word(ai,base,bits,mask);
    }
    return true;
}
void gcn_native_ai_advance(GcnNativeAi* ai,uint32_t cycles) {
    if(!ai || !(ai->control&PLAY))return;
    const uint32_t threshold=(ai->control&RATE)?20250u:30375u;
    ai->phase_x2+=(uint64_t)cycles*2u;
    while(ai->phase_x2>=threshold) {
        ai->phase_x2-=threshold;++ai->counter;
        if(ai->counter==ai->timing) {ai->control|=INTERRUPT;publish(ai);}
    }
}
uint64_t gcn_native_ai_deadline(const GcnNativeAi* ai) {
    if(!ai || !(ai->control&PLAY) || (ai->control&INTERRUPT))return UINT64_MAX;
    const uint32_t threshold=(ai->control&RATE)?20250u:30375u;
    uint64_t samples=(uint32_t)(ai->timing-ai->counter);
    if(!samples)samples=UINT64_C(1)<<32;
    const uint64_t needed=samples*threshold;
    return needed>ai->phase_x2?(needed-ai->phase_x2+1u)/2u:1u;
}
uint32_t gcn_native_ai_dma_rate(const GcnNativeAi* ai) {
    return ai && !(ai->control&DMA_RATE)?48000u:32000u;
}
