// SPDX-License-Identifier: MIT
// Console platform registration and presentation deadline binding only.
#include "gcnllr/native_audio_host.h"
#include "audio_host_private.hpp"
#include <recomp_audio_aurora.h>
#include <SDL3/SDL_timer.h>
#include <cstdlib>
#include <cstring>
namespace {
bool installed{},unpaced{};
uint64_t next_field_ns{};
void push(const s16* pcm,u32 frames){recomp_audio_aurora_push(pcm,frames);}
void set_rate(u32 rate){recomp_audio_aurora_set_rate(rate);}
}
extern "C" bool gcn_native_audio_host_start(bool silent,bool unlimited) {
    if(installed)return false;
    const char* device=std::getenv("GCNLLR_TEST_MUTED_AUDIO_DEVICE");
    RecompAudioAuroraOptions options{silent,unlimited,silent&&device&&!std::strcmp(device,"1"),std::getenv("GCNLLR_AUDIO_HITCH_TRACE")};
    if(!recomp_audio_aurora_start(&options))return false;
    DolPlatformOps ops{};ops.audio_push=push;ops.audio_set_sample_rate=set_rate;
    dol_platform_install(&ops);installed=true;unpaced=unlimited;next_field_ns=0;return true;
}
extern "C" bool gcn_native_audio_host_unpaced(void){return recomp_audio_aurora_unpaced();}
extern "C" uint64_t gcn_native_audio_host_submit_ns(void){return recomp_audio_aurora_submit_ns();}
extern "C" bool gcn_native_audio_host_observe_stream(void* stream){return recomp_audio_aurora_observe_stream(stream);}
extern "C" void gcn_native_audio_host_suppress(bool value){recomp_audio_aurora_suppress(value);}
extern "C" bool gcn_native_audio_host_present(void){return recomp_audio_aurora_present();}
extern "C" bool gcn_native_audio_host_pause(void){next_field_ns=0;return recomp_audio_aurora_pause();}
extern "C" bool gcn_native_audio_host_discontinuity(uint32_t rate){next_field_ns=0;return recomp_audio_aurora_discontinuity(rate);}
#ifdef RECOMP_AUDIO_AURORA_ROLLBACK
extern "C" void gcn_native_audio_host_replay(bool active,uint32_t rate){if(!active)next_field_ns=0;recomp_audio_aurora_replay(active,rate);}
#endif
extern "C" GcnNativeAudioHostStats gcn_native_audio_host_stats(void){
    const auto source=recomp_audio_aurora_stats();GcnNativeAudioHostStats result{};
    static_assert(sizeof(result)==sizeof(source));
    std::memcpy(&result,&source,sizeof(result));return result;
}
extern "C" void gcn_native_audio_host_stop(void){
    if(!installed)return;
    dol_platform_reset();recomp_audio_aurora_stop();installed=false;
}
extern "C" void gcn_native_wait_presentation(double seconds) {
    if(unpaced || !(seconds>0.0) || !(seconds<=1.0))return;
    const uint64_t period=static_cast<uint64_t>(seconds*1000000000.0+0.5);
    const uint64_t now=SDL_GetTicksNS();
    uint64_t deadline=next_field_ns;
    if(!deadline || (now>deadline && now-deadline>=period))deadline=now;
    next_field_ns=deadline+period;
    if(deadline>now)SDL_DelayPrecise(deadline-now);
}
