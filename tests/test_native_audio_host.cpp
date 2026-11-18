/* SPDX-License-Identifier: MIT */
#include "gcnllr/native_audio_host.h"
#include "audio_host_private.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <SDL3/SDL_timer.h>
int main() {
    const auto capture=std::filesystem::temp_directory_path()/
        ("gcnllr-audio-host-"+std::to_string(SDL_GetPerformanceCounter())+".pcm");
#ifdef _WIN32
    assert(!_putenv_s("DOL_AUDIO_SINK_CAPTURE",capture.string().c_str()));
#else
    assert(!setenv("DOL_AUDIO_SINK_CAPTURE",capture.string().c_str(),1));
#endif
    assert(gcn_native_audio_host_start(true,true));
    s16 pcm[512];for(int i=0;i<512;i++)pcm[i]=s16((i*61)%20000-10000);
    for (int first=0;first<256;first+=8) dol_platform_audio_push(pcm+2*first,8);
    auto* stream=gx_aurora::g_audio_stream;assert(stream && !gx_aurora::g_audio_playing);
    s16 actual[512]{};
    assert(SDL_GetAudioStreamData(stream,actual,sizeof(actual))==sizeof(actual));
    /* SDL's device resampler may round samples; exact producer bytes are
     * checked at its actual sink submission below. */
    char exhausted[4096];int drained=0;
    while (SDL_GetAudioStreamData(stream,exhausted,sizeof(exhausted))>0) assert(++drained<8);
    assert(SDL_GetAudioStreamData(stream,exhausted,sizeof(exhausted))==0);
    const auto stats=gcn_native_audio_host_stats();
    assert(stats.producer_frames==256 && stats.pushes==4 && stats.muted && !stats.failed);
    assert(!std::strcmp(stats.driver,"dummy"));
    assert(stats.stretched_pushes==0 && stats.dropped_frames==0);
    assert(stats.underrun_requests && stats.missing_bytes && stats.requested_bytes);
    dol_platform_audio_push(pcm,8);
    dol_platform_audio_set_sample_rate(48000);
    const auto rate_change=gcn_native_audio_host_stats();
    assert(rate_change.sample_rate==48000 && rate_change.pushes==5);
    dol_platform_audio_push(pcm+16,8);
    assert(gcn_native_audio_host_present());
    assert(gcn_native_audio_host_stats().pushes==6);
    dol_platform_audio_push(pcm+32,8);
    gcn_native_audio_host_stop();
    assert(!gx_aurora::g_audio_stream && !dol_platform_available());
    std::ifstream input(capture,std::ios::binary);
    input.read(reinterpret_cast<char*>(actual),sizeof(actual));
    assert(input.gcount()==sizeof(actual) && !std::memcmp(actual,pcm,sizeof(actual)));
    const size_t tail_bytes=48*sizeof(s16);
    input.read(reinterpret_cast<char*>(actual),tail_bytes);
    assert(input.gcount()==tail_bytes && !std::memcmp(actual,pcm,tail_bytes));
    assert(input.peek()==std::ifstream::traits_type::eof());input.close();
    assert(std::filesystem::remove(capture));
    std::puts("donor native audio: exact PCM, original cadence, measured missing requests, rate and lifecycle passed (dummy device)");
}
