/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_NATIVE_AUDIO_HOST_H
#define GCNLLR_NATIVE_AUDIO_HOST_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct GcnNativeAudioHostStats {
    uint64_t producer_frames,requested_bytes,missing_bytes,underrun_requests;
    uint64_t pushes,dropped_frames,low_queue_pushes,stretched_pushes;
    uint32_t sample_rate,queued_bytes,playing,failed,muted;
    char driver[32];
} GcnNativeAudioHostStats;
bool gcn_native_audio_host_start(bool muted,bool unpaced);
bool gcn_native_audio_host_present(void);
void gcn_native_audio_host_stop(void);
GcnNativeAudioHostStats gcn_native_audio_host_stats(void);
/* Used by the adapted donor sink, not a product provider selector. */
bool gcn_native_audio_host_unpaced(void);
bool gcn_native_audio_host_observe_stream(void* stream);
#ifdef __cplusplus
}
#endif
#endif
