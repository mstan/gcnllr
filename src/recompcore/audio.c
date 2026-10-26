/* SPDX-License-Identifier: GPL-3.0-or-later
 * BlueWake/RecompCore DSPHLE, ARAM and AI/DMA as one native service provider.
 * Mail/control and DMA/IRQ ordering are adapted from BlueWake's host main.c;
 * its DSP adapter and ARAM/DMA implementations are reused without decoding
 * guest DSP instructions. This build creates only the native HLE backend.
 */
#include "gcnllr/recompcore_audio.h"
#include "gcnllr/memory_access.h"
#include "dsp_adapter_c.h"
#include "aram_dma.h"
#include "audio_dma_stereo.h"
#include "gxruntime/audio_dma.h"
#include "gxruntime/aram.h"
#include <stdlib.h>
#include <string.h>
#define DSP_UPDATE_CYCLES 12600u

struct GcnRecompcoreAudio {
    CPUState* cpu;
    void* user;
    GcnAudioIrqFn irq;
    BluewakeDspAdapter* dsp;
    BluewakeAramDma aram;
    DolAudioDma dma;
    GcnRecompcoreAudioStats stats;
    u64 owed;
    u16 control;
    u16 mail_high;
    bool dsp_irq;
};

static void publish(GcnRecompcoreAudio* a) {
    const bool dsp = a->dsp_irq && (a->control & 0x100u);
    const bool aram = bluewake_aram_dma_interrupt_pending(&a->aram) && (a->control & 0x40u);
    if (a->irq) a->irq(a->user, dsp || aram || dol_audio_dma_dsp_interrupt_pending(&a->dma));
}

static u16 control_value(const GcnRecompcoreAudio* a) {
    u16 value=(a->control&~0x0C07u)|(bluewake_dsp_adapter_read_control(a->dsp)&0x0C07u);
    if(a->dsp_irq)value|=0x80u;
    if(bluewake_aram_dma_interrupt_pending(&a->aram))value|=0x20u;
    if(dol_audio_dma_interrupt_pending(&a->dma))value|=8u;
    return value;
}

static void interrupt(void* user) {
    GcnRecompcoreAudio* a = user;
    a->dsp_irq = true;
}

static u8* guest_pointer(void* user, u32 address, u32 size) {
    GcnRecompcoreAudio* a = user;
    if (address < a->cpu->ram_size) address |= 0x80000000u;
    u8* p=get_ram_ptr(a->cpu,address,size,NULL);
    /* The DSP callback serves reads and writes. Preserve the previous bytes
     * conservatively before lending the sized span; no owner work runs on a
     * foreign audio thread in this synchronous provider. */
    return p && gcn_native_memory_prepare_pointer(a->cpu->ram,a->cpu->ram_size,p,size,true) ? p:NULL;
}

static u64 timebase(void* user) {
    return ((GcnRecompcoreAudio*)user)->cpu->timebase;
}

static bool read_pcm(void* user, u32 address, u8* data, u32 size) {
    GcnRecompcoreAudio* a = user;
    u8* source = guest_pointer(a, address, size);
    if (!source) return false;
    memcpy(data, source, size);
    if (!bluewake_audio_dma_rl_to_lr(data,size)) return false;
    a->stats.pcm_frames += size / 4u;
    return true;
}

static void flush(GcnRecompcoreAudio* a) {
    u64 cycles = a->owed / 6u;
    a->owed %= 6u;
    while (cycles) {
        int slice = cycles > 0x7FFFFFFFu ? 0x7FFFFFFF : (int)cycles;
        bluewake_dsp_adapter_run_cycles(a->dsp, slice);
        a->stats.native_updates++;
        cycles -= (u32)slice;
    }
    publish(a);
}

GcnRecompcoreAudio* gcn_recompcore_audio_create(CPUState* cpu, void* user, GcnAudioIrqFn irq) {
    if (!cpu) return NULL;
    GcnRecompcoreAudio* a = calloc(1, sizeof(*a));
    if (!a) return NULL;
    a->cpu = cpu; a->user = user; a->irq = irq;
    aram_init();
    if (!aram_buffer()) { free(a); return NULL; }
    bluewake_aram_dma_init(&a->aram);
    dol_audio_dma_init(&a->dma);
    dol_audio_dma_set_work_rate(&a->dma, 486000000ull);
    a->dsp = bluewake_dsp_adapter_create_hle(a, guest_pointer, aram_buffer(), ARAM_SIZE, timebase, interrupt);
    if (!a->dsp || !bluewake_dsp_adapter_is_hle(a->dsp)) {
        bluewake_dsp_adapter_destroy(a->dsp); aram_free(); free(a); return NULL;
    }
    return a;
}

void gcn_recompcore_audio_destroy(GcnRecompcoreAudio* a) {
    if (!a) return;
    flush(a);
    bluewake_dsp_adapter_destroy(a->dsp);
    aram_free();
    free(a);
}

void gcn_recompcore_audio_advance(GcnRecompcoreAudio* a, u64 cpu_cycles) {
    if (!a) return;
    a->owed += cpu_cycles;
    a->stats.cpu_cycles += cpu_cycles;
    if (a->owed >= DSP_UPDATE_CYCLES) flush(a);
    dol_audio_dma_advance_stream(&a->dma, cpu_cycles);
    (void)dol_audio_dma_consume_pcm16_stereo_work(&a->dma, cpu_cycles, read_pcm, a);
    publish(a);
}
u64 gcn_recompcore_audio_deadline(const GcnRecompcoreAudio* a) {
    if(!a)return UINT64_MAX;
    u64 distance=a->owed<DSP_UPDATE_CYCLES?DSP_UPDATE_CYCLES-a->owed:1u;
    if((a->dma.control&DOL_AUDIO_DMA_ENABLE) && a->dma.work_units_per_chunk) {
        const u64 dma=a->dma.work_counter<a->dma.work_units_per_chunk?
            a->dma.work_units_per_chunk-a->dma.work_counter:1u;
        if(dma<distance)distance=dma;
    }
    return distance;
}

bool gcn_recompcore_audio_read(GcnRecompcoreAudio* a, u32 address, u8 size, u64* value) {
    if (!a || !value) return false;
    if (address >= 0xCC006C00u && (u64)address + size <= 0xCC006C20u) {
        dol_audio_dma_ai_mmio_read(&a->dma, address - 0xCC006C00u, size, value);
        return true;
    }
    if (address < 0xCC005000u || (u64)address + size > 0xCC005040u || (size != 2 && size != 4)) return false;
    if (size == 4 && address < 0xCC005020u) {
        u64 high, low;
        if (!gcn_recompcore_audio_read(a,address,2,&high) || !gcn_recompcore_audio_read(a,address+2,2,&low)) return false;
        *value = (high << 16) | low; return true;
    }
    switch (address) {
    case 0xCC005000u: *value = bluewake_dsp_adapter_peek_cpu_mailbox(a->dsp) >> 16; break;
    case 0xCC005002u: *value = (u16)bluewake_dsp_adapter_peek_cpu_mailbox(a->dsp); break;
    case 0xCC005004u:
        flush(a); a->stats.mailbox_reads++;
        *value = bluewake_dsp_adapter_peek_dsp_mailbox(a->dsp) >> 16; break;
    case 0xCC005006u:
        *value = bluewake_dsp_adapter_read_dsp_mailbox_low(a->dsp); a->stats.mailbox_reads++; break;
    case 0xCC00500Au:
        *value=control_value(a);
        break;
    case 0xCC005016u: *value = aram_buffer() ? 1u : 0u; break;
    default:
        if (bluewake_aram_dma_contains(address)) *value = bluewake_aram_dma_read(&a->aram,address,size);
        else dol_audio_dma_dsp_mmio_read(&a->dma,address-0xCC005000u,size,value);
    }
    publish(a);
    return true;
}

bool gcn_recompcore_audio_write(GcnRecompcoreAudio* a, u32 address, u8 size, u64 value) {
    if (!a) return false;
    if (address >= 0xCC006C00u && (u64)address + size <= 0xCC006C20u) {
        dol_audio_dma_ai_mmio_write(&a->dma,address-0xCC006C00u,size,value); return true;
    }
    if (address < 0xCC005000u || (u64)address + size > 0xCC005040u || (size != 2 && size != 4)) return false;
    if (size == 4 && address < 0xCC005020u)
        return gcn_recompcore_audio_write(a,address,2,value>>16) &&
               gcn_recompcore_audio_write(a,address+2,2,(u16)value);
    switch (address) {
    case 0xCC005000u: a->mail_high = (u16)value; break;
    case 0xCC005002u:
        flush(a);
        bluewake_dsp_adapter_write_cpu_mailbox(a->dsp, ((u32)a->mail_high << 16) | (u16)value);
        a->stats.mailbox_writes++; break;
    case 0xCC00500Au:
        flush(a);
        if (value & 0x80u) a->dsp_irq = false;
        if (value & 0x20u) bluewake_aram_dma_acknowledge(&a->aram);
        a->control = (u16)value & (u16)~0xA8u;
        bluewake_dsp_adapter_write_control(a->dsp,(u16)value);
        dol_audio_dma_dsp_mmio_write(&a->dma,0xAu,size,value & ~1u);
        break;
    default:
        if (bluewake_aram_dma_contains(address)) {
            if (!bluewake_aram_dma_write(&a->aram,a->cpu,address,size,value)) return false;
            a->stats.aram_transfers = a->aram.transfer_count;
        } else dol_audio_dma_dsp_mmio_write(&a->dma,address-0xCC005000u,size,value);
    }
    publish(a);
    return true;
}

GcnRecompcoreAudioStats gcn_recompcore_audio_stats(const GcnRecompcoreAudio* a) {
    const GcnRecompcoreAudioStats empty = {0};
    if (!a) return empty;
    GcnRecompcoreAudioStats result=a->stats;
    result.control=control_value(a);
    result.mail_to_dsp=bluewake_dsp_adapter_peek_cpu_mailbox(a->dsp);
    result.mail_from_dsp=bluewake_dsp_adapter_peek_dsp_mailbox(a->dsp);
    return result;
}
