/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef GCNLLR_NATIVE_AUDIO_H
#define GCNLLR_NATIVE_AUDIO_H
#include "gcnllr/native_dsp.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct GcnNativeAudio GcnNativeAudio;
typedef struct GcnNativeAudioConfig {
    /* Caller-owned MEM1/ARAM/ROMs and synchronous owner memory/time callbacks.
     * The common device supplies its own engine interrupt latch. */
    GcnDspEngineConfig engine;
    void (*irq)(void* user,uint32_t pi_cause,bool asserted);
    /* Clock the disc stream on AI sample boundaries and mix at AID delivery. */
    void* disc;
    bool (*stream)(void*,uint32_t ticks,uint32_t control,uint32_t volume,uint32_t rate,
                   bool dma,uint8_t* bytes,uint32_t frames);
} GcnNativeAudioConfig;
typedef struct GcnNativeAudioStats {
    uint64_t cpu_cycles,engine_updates,dsp_cycle_budget,pcm_frames;
    uint64_t mailbox_reads,mailbox_writes,aram_transfers;
    GcnDspEngineStats dsp;
    uint32_t failed,control,mail_to_high,mail_from_high;
} GcnNativeAudioStats;
GcnNativeAudio* gcn_native_audio_create(const GcnNativeAudioConfig*);
void gcn_native_audio_destroy(GcnNativeAudio*);
bool gcn_native_audio_advance(GcnNativeAudio*,uint64_t cpu_cycles);
uint64_t gcn_native_audio_deadline(const GcnNativeAudio*);
/* Pure service cursor observation; does not flush or read engine registers. */
uint64_t gcn_native_audio_cycles(const GcnNativeAudio*);
/* Return whether the MMIO address is handled. Device failures remain handled
 * and latch failed; they must not fall through to another MMIO provider. */
bool gcn_native_audio_read(GcnNativeAudio*,uint32_t address,uint8_t size,uint64_t*);
bool gcn_native_audio_write(GcnNativeAudio*,uint32_t address,uint8_t size,uint64_t);
GcnNativeAudioStats gcn_native_audio_stats(const GcnNativeAudio*);
/* Current-build device state. The machine saves RAM/ARAM and owns the host
 * audio queue. The caller frees the captured byte buffer. */
bool gcn_native_audio_capture(GcnNativeAudio*,uint8_t** bytes,size_t* size);
bool gcn_native_audio_restore(GcnNativeAudio*,const uint8_t* bytes,size_t size);
uint32_t gcn_native_audio_output_rate(const GcnNativeAudio*);
#ifdef __cplusplus
}
#endif
#endif
