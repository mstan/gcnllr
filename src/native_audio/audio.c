/* SPDX-License-Identifier: GPL-3.0-or-later
 * Common Flipper audio hardware for build-selected DSP HLE/AOT engines.
 * ARAM register/copy/completion behavior: maintained dsp_regs.c and pinned
 * RecompCore Core/HW/DSP.cpp. AID/PCM: BlueWake/GXRuntime audio_dma.c.
 * No CPU executor, synthetic boot state or foreign-thread memory access.
 */
#include "gcnllr/native_audio.h"
#include "gcnllr/native_ai.h"
#include "audio_dma_stereo.h"
#include "gxruntime/audio_dma.h"
#include <stdlib.h>
#include <string.h>

static const uint32_t DSP_BASE=UINT32_C(0xCC005000),AI_BASE=UINT32_C(0xCC006C00);
enum { ARAM_BYTES=0x1000000u,ENGINE_MASK=0xC07u,ENGINE_BATCH=12600u };
struct GcnNativeAudio {
    GcnNativeAudioConfig config;
    GcnDspEngine* engine;
    GcnNativeAi ai;
    DolAudioDma dma;
    GcnNativeAudioStats stats;
    uint64_t owed,aram_left,aid_events[201];
    uint16_t aid_head,aid_count;
    uint16_t regs[32],masks;
    bool failed,dsp_irq,aram_irq,aram_active,engine_pending;
};
static bool fail(GcnNativeAudio* a) {a->failed=true;return false;}
static void publish(GcnNativeAudio* a) {
    const bool pending=(a->dsp_irq && (a->masks&0x100u)) ||
        (a->aram_irq && (a->masks&0x40u)) || dol_audio_dma_dsp_interrupt_pending(&a->dma);
    if(a->config.irq)a->config.irq(a->config.engine.user,0x40u,pending);
}
static void ai_irq(void* user,bool level) {
    GcnNativeAudio* a=user;
    if(a->config.irq)a->config.irq(a->config.engine.user,0x20u,level);
}
static bool prepare(void* user,uint32_t at,uint32_t size,bool writing) {
    GcnNativeAudio* a=user;const GcnDspEngineConfig* c=&a->config.engine;
    return !a->failed && (c->prepare(c->user,at,size,writing) || fail(a));
}
static bool written(void* user,uint32_t at,uint32_t size) {
    GcnNativeAudio* a=user;const GcnDspEngineConfig* c=&a->config.engine;
    return !a->failed && (c->written(c->user,at,size) || fail(a));
}
static uint64_t timebase(void* user) {
    GcnNativeAudio* a=user;return a->config.engine.timebase(a->config.engine.user);
}
static void dsp_irq(void* user) {((GcnNativeAudio*)user)->dsp_irq=true;}
static bool flush(GcnNativeAudio* a) {
    if(a->failed)return false;
    uint64_t budget=a->owed/6u;
    a->stats.dsp_cycle_budget+=budget;
    a->owed%=6u;
    while(budget && a->engine_pending) {
        const uint32_t slice=budget>UINT32_MAX?UINT32_MAX:(uint32_t)budget;
        if(!gcn_dsp_engine_run(a->engine,slice))return fail(a);
        a->stats.engine_updates++;budget-=slice;
        a->engine_pending=gcn_dsp_engine_update_pending(a->engine);
    }
    publish(a);return true;
}
static uint64_t dma_deadline(const GcnNativeAudio* a) {
    if(!(a->dma.control&DOL_AUDIO_DMA_ENABLE))return UINT64_MAX;
    return a->dma.work_counter<a->dma.work_units_per_chunk?
        a->dma.work_units_per_chunk-a->dma.work_counter:1u;
}
static uint64_t aid_deadline(const GcnNativeAudio* a) {
    if(!a->aid_count)return UINT64_MAX;
    const uint64_t due=a->aid_events[a->aid_head];
    return due>a->stats.cpu_cycles?due-a->stats.cpu_cycles:1u;
}
static bool schedule_aid(GcnNativeAudio* a) {
    const uint64_t due=a->stats.cpu_cycles+200u;
    // Enabling twice at the same guest instant can coalesce the same latched
    // result. Distinct instants remain separate events, including after reset.
    if(a->aid_count && a->aid_events[(a->aid_head+a->aid_count-1u)%201u]==due)return true;
    if(a->aid_count==201u)return fail(a);
    a->aid_events[(a->aid_head+a->aid_count)%201u]=due;++a->aid_count;return true;
}
uint64_t gcn_native_audio_deadline(const GcnNativeAudio* a) {
    if(!a || a->failed)return UINT64_MAX;
    uint64_t next=UINT64_MAX;
    if(a->engine_pending)next=a->owed<ENGINE_BATCH?ENGINE_BATCH-a->owed:1u;
    uint64_t n=dma_deadline(a);if(n<next)next=n;
    n=gcn_native_ai_deadline(&a->ai);if(n<next)next=n;
    if(a->aram_active && a->aram_left<next)next=a->aram_left;
    n=aid_deadline(a);if(n<next)next=n;
    return next?next:1u;
}
static bool read_pcm(void* user,uint32_t address,uint8_t* data,uint32_t size) {
    GcnNativeAudio* a=user;const GcnDspEngineConfig* c=&a->config.engine;
    const uint32_t at=address&0x1fffffffu;
    if(at>c->mem1_size || size>c->mem1_size-at || !flush(a) ||
       !prepare(a,at,size,false))return fail(a);
    memcpy(data,c->mem1+at,size);
    if(!bluewake_audio_dma_rl_to_lr(data,size))return fail(a);
    if(a->config.stream && !a->config.stream(a->config.disc,0,a->ai.control,a->ai.volume,
            a->dma.sample_rate,true,data,size/4u))return fail(a);
    a->stats.pcm_frames+=size/4u;return true;
}
uint64_t gcn_native_audio_cycles(const GcnNativeAudio* a) {
    return a?a->stats.cpu_cycles:0;
}
bool gcn_native_audio_advance(GcnNativeAudio* a,uint64_t cycles) {
    if(!a || a->failed)return false;
    while(cycles) {
        uint64_t step=gcn_native_audio_deadline(a);if(step>cycles)step=cycles;
        if(step>UINT32_MAX)step=UINT32_MAX;
        const bool pcm_due=step>=dma_deadline(a);
        a->stats.cpu_cycles+=step;a->owed+=step;
        const uint32_t counter=a->ai.counter;
        gcn_native_ai_advance(&a->ai,(uint32_t)step);
        if(a->ai.counter!=counter && a->config.stream &&
           !a->config.stream(a->config.disc,a->ai.counter-counter,a->ai.control,a->ai.volume,
              a->dma.sample_rate,(a->dma.control&DOL_AUDIO_DMA_ENABLE)!=0,NULL,0))return fail(a);
        if(a->aram_active) {
            if(step>=a->aram_left) {a->aram_active=false;a->aram_left=0;a->aram_irq=true;}
            else a->aram_left-=step;
        }
        while(a->aid_count && a->aid_events[a->aid_head]<=a->stats.cpu_cycles) {
            a->aid_head=(a->aid_head+1u)%201u;--a->aid_count;a->dma.interrupt_pending=true;
        }
        if((pcm_due || (a->engine_pending && a->owed>=ENGINE_BATCH)) && !flush(a))return false;
        // Discard only complete idle polling slots. MMIO and PCM continue to
        // restart the old update phase after their actual synchronization.
        if(!a->engine_pending && a->owed>=ENGINE_BATCH) {
            const uint64_t residual=a->owed%ENGINE_BATCH;
            a->stats.dsp_cycle_budget+=(a->owed-residual)/6u;
            a->owed=residual;
        }
        // false also means no chunk was due. read_pcm latches actual errors.
        (void)dol_audio_dma_consume_pcm16_stereo_work(&a->dma,step,read_pcm,a);
        if(a->failed)return false;
        publish(a);cycles-=step;
    }
    return true;
}
static bool control(GcnNativeAudio* a,uint16_t* out) {
    uint16_t core=0;
    if(a->failed || !gcn_dsp_engine_read_control(a->engine,&core))return fail(a);
    *out=(core&ENGINE_MASK)|a->masks|(a->dsp_irq?0x80u:0u)|
        (a->aram_irq?0x20u:0u)|(a->aram_active?0x200u:0u)|
        (dol_audio_dma_interrupt_pending(&a->dma)?8u:0u);
    return true;
}
static bool aram_transfer(GcnNativeAudio* a) {
    const GcnDspEngineConfig* c=&a->config.engine;
    uint32_t main=((uint32_t)a->regs[0x20/2]<<16)|a->regs[0x22/2];
    uint32_t aram=((uint32_t)a->regs[0x24/2]<<16)|a->regs[0x26/2];
    const uint32_t count=((uint32_t)(a->regs[0x28/2]&0x3ffu)<<16)|a->regs[0x2a/2];
    const bool to_main=(a->regs[0x28/2]&0x8000u)!=0;
    main&=0x3ffffffu;aram&=0x3ffffffu;
    if(a->aram_active || main>c->mem1_size || count>c->mem1_size-main)return fail(a);
    // Routing uses the initial address. An ARAM-started transfer keeps wrapping
    // through its physical mask even if it crosses 16 MiB. HSP is the separate
    // upper window; its configured no-device handler leaves all bytes alone.
    if(count && aram<ARAM_BYTES) {
        if(!prepare(a,main,count,to_main) || (to_main && !written(a,main,count)))return false;
        uint32_t remaining=count;
        while(remaining) {
            const uint32_t at=aram&(ARAM_BYTES-1u);
            uint32_t n=ARAM_BYTES-at;if(n>remaining)n=remaining;
            const bool mirror=!to_main && (a->regs[0x12/2]&15u)==4u && aram<0x400000u;
            if(mirror && n>0x400000u-aram)n=0x400000u-aram;
            if(to_main)memcpy(c->mem1+main,c->aram+at,n);
            else {
                if(mirror)memcpy(c->aram+aram+0x400000u,c->mem1+main,n);
                memcpy(c->aram+at,c->mem1+main,n);
            }
            main+=n;aram+=n;remaining-=n;
        }
    }else {main+=count;aram+=count;}
    a->regs[0x20/2]=(uint16_t)(main>>16);a->regs[0x22/2]=(uint16_t)main;
    a->regs[0x24/2]=(uint16_t)(aram>>16);a->regs[0x26/2]=(uint16_t)aram;
    a->regs[0x28/2]&=0x8000u;a->regs[0x2a/2]=0;
    a->aram_active=true;a->aram_left=(uint64_t)(count/32u)*246u;
    if(!a->aram_left)a->aram_left=1;
    ++a->stats.aram_transfers;return true;
}
static bool access(uint32_t address,uint8_t size) {
    return (size==2 || size==4) && !(address&1u) && address>=DSP_BASE &&
        (uint64_t)address+size<=DSP_BASE+0x40u;
}
static bool read16(GcnNativeAudio* a,uint32_t offset,uint16_t* out) {
    if(offset<8) {
        a->stats.mailbox_reads++;
        return gcn_dsp_engine_read_mail(a->engine,offset<4,(offset&2u)!=0,out) || fail(a);
    }
    if(offset==0xA)return control(a,out);
    if(offset>=0x30) {uint64_t value=0;dol_audio_dma_dsp_mmio_read(&a->dma,offset,2,&value);*out=(uint16_t)value;}
    else *out=a->regs[offset/2];
    return true;
}
bool gcn_native_audio_read(GcnNativeAudio* a,uint32_t address,uint8_t size,uint64_t* out) {
    if(!a || !out)return false;
    if(address>=AI_BASE && (uint64_t)address+size<=AI_BASE+32u)
        return gcn_native_ai_read(&a->ai,address-AI_BASE,size,out);
    if(!access(address,size))return false;
    *out=0;if(!flush(a))return true;
    uint16_t high=0,low=0;
    if(!read16(a,address-DSP_BASE,&high))return true;
    if(size==4) {if(!read16(a,address-DSP_BASE+2,&low))return true;*out=(uint32_t)high<<16|low;}
    else *out=high;
    a->engine_pending=gcn_dsp_engine_update_pending(a->engine);
    publish(a);return true;
}
static bool write16(GcnNativeAudio* a,uint32_t offset,uint16_t value) {
    if(offset<4) {
        a->stats.mailbox_writes++;
        return gcn_dsp_engine_write_mail(a->engine,offset==2,value) || fail(a);
    }
    if(offset<8)return fail(a); // DSP-owned output mailbox.
    if(offset==0xA) {
        if(!gcn_dsp_engine_write_control(a->engine,value&ENGINE_MASK))return fail(a);
        if(value&0x80u)a->dsp_irq=false;
        if(value&0x20u)a->aram_irq=false;
        a->masks=value&0x150u;
        dol_audio_dma_dsp_mmio_write(&a->dma,0xA,2,value&0x18u);
        if(value&1u)dol_audio_dma_dsp_mmio_write(&a->dma,0x36,2,0);
        return true;
    }
    if(offset>=0x30) {
        const bool enabled=(a->dma.control&DOL_AUDIO_DMA_ENABLE)!=0;
        const bool pending=a->dma.interrupt_pending;
        dol_audio_dma_dsp_mmio_write(&a->dma,offset,2,value);
        if(!enabled && (a->dma.control&DOL_AUDIO_DMA_ENABLE)) {
            // Keep an already latched IRQ; defer only this enable event.
            a->dma.interrupt_pending=pending;if(!schedule_aid(a))return false;
        }
        return true;
    }
    switch(offset) {
    case 0x16:return true; // hardware ready/read-only
    case 0x12:value&=0x7fu;break;case 0x1a:value&=0x7ffu;break;
    case 0x20:case 0x24:value&=0x3ffu;break;
    case 0x22:case 0x26:case 0x2a:value&=0xffe0u;break;
    case 0x28:value&=0x83ffu;break;default:break;
    }
    a->regs[offset/2]=value;
    return offset!=0x2a || aram_transfer(a);
}
bool gcn_native_audio_write(GcnNativeAudio* a,uint32_t address,uint8_t size,uint64_t value) {
    if(!a)return false;
    if(address>=AI_BASE && (uint64_t)address+size<=AI_BASE+32u) {
        if(a->failed) {uint64_t ignored;return gcn_native_ai_read(&a->ai,address-AI_BASE,size,&ignored);}
        if(!gcn_native_ai_write(&a->ai,address-AI_BASE,size,value))return false;
        uint64_t cr=0;gcn_native_ai_read(&a->ai,0,4,&cr);
        // Reuse the donor's rate notification and AID cadence, not its separate
        // streaming-counter/register approximation. AI above owns that state.
        dol_audio_dma_ai_mmio_write(&a->dma,0,4,cr);return true;
    }
    if(!access(address,size))return false;
    if(!flush(a))return true;
    if(size==4 && !write16(a,address-DSP_BASE,(uint16_t)(value>>16)))return true;
    (void)write16(a,address-DSP_BASE+(size==4?2u:0u),(uint16_t)value);
    a->engine_pending=gcn_dsp_engine_update_pending(a->engine);
    publish(a);return true;
}
GcnNativeAudio* gcn_native_audio_create(const GcnNativeAudioConfig* c) {
    if(!c || !c->engine.mem1 || !c->engine.mem1_size || !c->engine.aram ||
       c->engine.aram_size!=ARAM_BYTES || !c->engine.prepare || !c->engine.written ||
       !c->engine.timebase)return NULL;
    GcnNativeAudio* a=calloc(1,sizeof(*a));if(!a)return NULL;a->config=*c;
    gcn_native_ai_init(&a->ai,ai_irq,a);
    dol_audio_dma_init(&a->dma);dol_audio_dma_set_work_rate(&a->dma,486000000u);
    a->regs[0x16/2]=1;a->regs[0x1a/2]=156;
    GcnDspEngineConfig engine=c->engine;engine.user=a;engine.prepare=prepare;
    engine.written=written;engine.timebase=timebase;engine.interrupt=dsp_irq;
    a->engine=gcn_dsp_engine_create(&engine);
    if(!a->engine) {free(a);return NULL;}
    a->engine_pending=gcn_dsp_engine_update_pending(a->engine);
    return a;
}
GcnNativeAudioStats gcn_native_audio_stats(const GcnNativeAudio* source) {
    GcnNativeAudioStats stats={0};if(!source) {stats.failed=1;return stats;}
    GcnNativeAudio* a=(GcnNativeAudio*)source;stats=a->stats;
    uint16_t csr=0;(void)control(a,&csr);stats.control=csr;
    stats.dsp=gcn_dsp_engine_stats(a->engine);stats.failed=a->failed || stats.dsp.failed;
    stats.mail_to_high=gcn_dsp_engine_peek_mail_high(a->engine,true);
    stats.mail_from_high=gcn_dsp_engine_peek_mail_high(a->engine,false);
    return stats;
}
void gcn_native_audio_destroy(GcnNativeAudio* a) {
    if(!a)return;
    if(!a->failed)(void)flush(a);
    gcn_dsp_engine_destroy(a->engine);free(a);
}

enum { AUDIO_STATE_VERSION=1u, STATE_DSP_IRQ=1u, STATE_ARAM_IRQ=2u,
       STATE_ARAM_ACTIVE=4u, STATE_ENGINE_PENDING=8u };
typedef struct GcnNativeAudioState {
    uint32_t version,engine_size;
    uint32_t ai_control,ai_volume,ai_counter,ai_timing;
    uint64_t ai_phase,cycles,owed,aram_left;
    DolAudioDma dma;
    uint64_t aid_events[201];
    uint16_t aid_head,aid_count,regs[32],masks;
    uint32_t flags;
} GcnNativeAudioState;

bool gcn_native_audio_capture(GcnNativeAudio* a,uint8_t** bytes,size_t* size) {
    if(!bytes || !size)return false;
    *bytes=NULL;*size=0;
    if(!a || a->failed)return false;
    uint8_t* dsp=NULL;size_t dsp_size=0;
    if(!gcn_dsp_engine_capture(a->engine,&dsp,&dsp_size))return false;
    GcnNativeAudioState state={0};
    if(dsp_size>UINT32_MAX || dsp_size>SIZE_MAX-sizeof(state)) {free(dsp);return false;}
    uint8_t* buffer=malloc(sizeof(state)+dsp_size);
    if(!buffer) {free(dsp);return false;}
    state.version=AUDIO_STATE_VERSION;state.engine_size=(uint32_t)dsp_size;
    state.ai_control=a->ai.control;state.ai_volume=a->ai.volume;
    state.ai_counter=a->ai.counter;state.ai_timing=a->ai.timing;state.ai_phase=a->ai.phase_x2;
    state.cycles=a->stats.cpu_cycles;state.owed=a->owed;state.aram_left=a->aram_left;
    state.dma=a->dma;
    state.aid_head=a->aid_head;state.aid_count=a->aid_count;state.masks=a->masks;
    for(unsigned i=0;i<a->aid_count;i++) {
        const unsigned slot=(a->aid_head+i)%201u;
        state.aid_events[slot]=a->aid_events[slot];
    }
    memcpy(state.regs,a->regs,sizeof(state.regs));
    state.flags=(a->dsp_irq ? STATE_DSP_IRQ : 0u)|(a->aram_irq ? STATE_ARAM_IRQ : 0u)|
        (a->aram_active ? STATE_ARAM_ACTIVE : 0u)|(a->engine_pending ? STATE_ENGINE_PENDING : 0u);
    memcpy(buffer,&state,sizeof(state));
    memcpy(buffer+sizeof(state),dsp,dsp_size);free(dsp);
    *bytes=buffer;*size=sizeof(state)+dsp_size;
    return true;
}

bool gcn_native_audio_restore(GcnNativeAudio* a,const uint8_t* bytes,size_t size) {
    GcnNativeAudioState state;
    if(!a || a->failed || !bytes || size<sizeof(state))return false;
    memcpy(&state,bytes,sizeof(state));
    if(state.version!=AUDIO_STATE_VERSION || !state.engine_size || state.engine_size!=size-sizeof(state) ||
       state.aid_head>=201u || state.aid_count>201u || state.flags&~15u ||
       ((const uint8_t*)&state.dma)[offsetof(DolAudioDma,interrupt_pending)]>1u ||
       state.dma.work_units_per_second!=486000000u || !state.dma.work_units_per_chunk ||
       (state.dma.sample_rate!=DOL_AUDIO_DMA_32KHZ && state.dma.sample_rate!=DOL_AUDIO_DMA_48KHZ) ||
       (bool)(state.flags&STATE_ARAM_ACTIVE)!=(state.aram_left!=0))return false;
    uint64_t previous=state.cycles;
    for(unsigned i=0;i<state.aid_count;i++) {
        const uint64_t due=state.aid_events[(state.aid_head+i)%201u];
        if(due<=previous || due-state.cycles>200u)return false;
        previous=due;
    }
    if(!gcn_dsp_engine_restore(a->engine,bytes+sizeof(state),state.engine_size))return false;
    a->ai.control=state.ai_control;a->ai.volume=state.ai_volume;
    a->ai.counter=state.ai_counter;a->ai.timing=state.ai_timing;a->ai.phase_x2=state.ai_phase;
    a->stats.cpu_cycles=state.cycles;a->owed=state.owed;a->aram_left=state.aram_left;
    a->dma=state.dma;a->aid_head=state.aid_head;a->aid_count=state.aid_count;a->masks=state.masks;
    memcpy(a->aid_events,state.aid_events,sizeof(state.aid_events));
    memcpy(a->regs,state.regs,sizeof(state.regs));
    a->dsp_irq=(state.flags&STATE_DSP_IRQ)!=0;a->aram_irq=(state.flags&STATE_ARAM_IRQ)!=0;
    a->aram_active=(state.flags&STATE_ARAM_ACTIVE)!=0;a->engine_pending=(state.flags&STATE_ENGINE_PENDING)!=0;
    ai_irq(a,(a->ai.control&0xcu)==0xcu);
    publish(a);
    return true;
}

uint32_t gcn_native_audio_output_rate(const GcnNativeAudio* a) {return a->dma.sample_rate;}
