/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_RECOMPCORE_AUDIO_H
#define GCNLLR_RECOMPCORE_AUDIO_H
#include "core/cpu.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct GcnRecompcoreAudio GcnRecompcoreAudio;
typedef void (*GcnAudioIrqFn)(void* user, bool asserted);
typedef struct GcnRecompcoreAudioStats {
    u64 native_updates;
    u64 cpu_cycles;
    u64 pcm_frames;
    u64 mailbox_reads;
    u64 mailbox_writes;
    u64 aram_transfers;
    u32 control,mail_to_dsp,mail_from_dsp;
} GcnRecompcoreAudioStats;
GcnRecompcoreAudio* gcn_recompcore_audio_create(CPUState* cpu, void* user, GcnAudioIrqFn irq);
void gcn_recompcore_audio_destroy(GcnRecompcoreAudio* audio);
void gcn_recompcore_audio_advance(GcnRecompcoreAudio* audio, u64 cpu_cycles);
bool gcn_recompcore_audio_read(GcnRecompcoreAudio* audio, u32 address, u8 size, u64* value);
bool gcn_recompcore_audio_write(GcnRecompcoreAudio* audio, u32 address, u8 size, u64 value);
GcnRecompcoreAudioStats gcn_recompcore_audio_stats(const GcnRecompcoreAudio* audio);
u64 gcn_recompcore_audio_deadline(const GcnRecompcoreAudio* audio);
#ifdef __cplusplus
}
#endif
#endif
