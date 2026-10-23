/* SPDX-License-Identifier: MIT */
/* Explicit Windows hardware check, not a mandatory ROM-free CTest. */
#include "host/host_audio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#endif
int main(void) {
#ifdef _WIN32
    _putenv_s("GCN_AUDIO","1");_putenv_s("GCN_AUDIO_MUTE","1");
    _putenv_s("GCN_AUDIO_CAPTURE","");
    if (!gcn_host_audio_start(32000)) return 1;
    u8 samples[2048];
    for (unsigned i=0;i<sizeof(samples);i+=4) {
        samples[i]=0x12;samples[i+1]=0x34;samples[i+2]=0xED;samples[i+3]=0xCC;
    }
    for (unsigned i=0;i<188;i++) gcn_host_audio_submit_be_s16(NULL,samples,sizeof(samples));
    GcnHostAudioStats s;gcn_host_audio_get_stats(&s);
    printf("{\"enabled\":%u,\"device_open\":%u,\"output_muted\":%u,\"frames\":%llu,\"packets\":%llu,\"underruns\":%llu,\"dropped\":%llu}\n",
        s.enabled,s.device_open,s.output_muted,(unsigned long long)s.frames_received,
        (unsigned long long)s.buffers_submitted,(unsigned long long)s.underruns,(unsigned long long)s.dropped_frames);
    const int ok=s.enabled && s.device_open && s.output_muted && s.frames_received==188u*512u &&
        s.buffers_submitted>10 && !s.underruns && !s.dropped_frames;
    gcn_host_audio_stop();
    return !ok;
#else
    return 77;
#endif
}
