/* SPDX-License-Identifier: MIT */
#include "host/host_audio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define SET(key,value) _putenv_s(key,value)
#else
#define SET(key,value) setenv(key,value,1)
#endif
#define CHECK(value) do { if (!(value)) { fprintf(stderr,"FAIL line %d\n",__LINE__); return 1; } } while (0)

int main(int argc, char** argv) {
    CHECK(argc == 2);
    remove(argv[1]); /* exact disposable test file passed by CTest */
    SET("GCN_AUDIO", "0");
    SET("GCN_AUDIO_CAPTURE", argv[1]);
    SET("GCN_AUDIO_CAPTURE_FRAMES", "2");
    CHECK(gcn_host_audio_start(32000));
    const u8 source[] = {0x12,0x34,0xFE,0xDC, 0x80,0,0x7F,0xFF, 1,2,3,4};
    const u8 expected[] = {0xDC,0xFE,0x34,0x12, 0xFF,0x7F,0,0x80};
    gcn_host_audio_submit_be_s16(NULL, source, sizeof(source));
    gcn_host_audio_submit_be_s16(NULL, source, sizeof(source));
    GcnHostAudioStats stats;
    gcn_host_audio_get_stats(&stats);
    CHECK(!stats.enabled && !stats.device_open && !stats.capture_failed);
    CHECK(stats.frames_received == 0 && stats.capture_frames == 2);
    CHECK(stats.emulated_frames == 6); /* all real PCM, beyond capture limit */
    CHECK(stats.capture_signal_frames == 2 && stats.capture_peak == 32768);
    gcn_host_audio_stop();
    u8 wav[53] = {0};
    FILE* file = fopen(argv[1], "rb");
    CHECK(file && fread(wav, 1, sizeof(wav), file) == 52);
    fclose(file);
    CHECK(!memcmp(wav,"RIFF",4) && !memcmp(wav+8,"WAVEfmt ",8));
    CHECK(wav[4] == 44 && wav[40] == 8 && wav[22] == 2 && wav[34] == 16);
    CHECK(!memcmp(wav+44,expected,sizeof(expected)));
    /* New captures cannot truncate earlier evidence or a native save. */
    CHECK(!gcn_host_audio_start(32000));
    gcn_host_audio_get_stats(&stats);
    CHECK(stats.capture_failed);
    file = fopen(argv[1], "rb");
    CHECK(file && fread(wav,1,sizeof(wav),file) == 52);
    fclose(file);
    CHECK(!memcmp(wav+44,expected,sizeof(expected)));
    CHECK(remove(argv[1]) == 0);
    return 0;
}
