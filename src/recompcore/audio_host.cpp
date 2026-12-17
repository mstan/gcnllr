// SPDX-License-Identifier: MIT
// Console platform registration and presentation deadline binding only.
#include "gcnllr/native_audio_host.h"
#include "audio_host_private.hpp"
#include <recomp_audio_aurora.h>
#include <retro_presentation/pacing.h>
#include <SDL3/SDL_timer.h>
#include <cstdlib>
#include <cstring>
namespace {
bool installed{},unpaced{},start_unpaced{},boot_suppressed{},fast_forward{};
// Field presentation deadlines: recomp-presentation-core's catch-up pacer.
// A picture can span two VI fields, so one late picture is absorbed by the
// lighter field; longer gaps (pause, suspend) start a fresh cadence.
RetroCatchupPacer field_pacer{};
void push(const s16* pcm,u32 frames){recomp_audio_aurora_push(pcm,frames);}
void set_rate(u32 rate){recomp_audio_aurora_set_rate(rate);}
}
extern "C" bool gcn_native_audio_host_start(bool silent,bool unlimited) {
    if(installed)return false;
    const char* device=std::getenv("GCNLLR_TEST_MUTED_AUDIO_DEVICE");
    RecompAudioAuroraOptions options{silent,unlimited,silent&&device&&!std::strcmp(device,"1"),std::getenv("GCNLLR_AUDIO_HITCH_TRACE")};
    if(!recomp_audio_aurora_start(&options))return false;
    DolPlatformOps ops{};ops.audio_push=push;ops.audio_set_sample_rate=set_rate;
    dol_platform_install(&ops);installed=true;unpaced=start_unpaced=unlimited;boot_suppressed=fast_forward=false;field_pacer.next_deadline=0;return true;
}
extern "C" bool gcn_native_audio_host_unpaced(void){return recomp_audio_aurora_unpaced();}
extern "C" uint64_t gcn_native_audio_host_submit_ns(void){return recomp_audio_aurora_submit_ns();}
extern "C" bool gcn_native_audio_host_observe_stream(void* stream){return recomp_audio_aurora_observe_stream(stream);}
extern "C" void gcn_native_audio_host_suppress(bool value){boot_suppressed=value;recomp_audio_aurora_suppress(boot_suppressed||fast_forward);}
// Session replay fast-forward: unpaced and silent until the paced field, then
// the session's own pacing and audio resume from a clean stream.
extern "C" bool gcn_native_audio_host_set_fast_forward(bool value,uint32_t rate){
    if(!installed || value==fast_forward)return installed;
    fast_forward=value;unpaced=value||start_unpaced;field_pacer.next_deadline=0;
    recomp_audio_aurora_suppress(boot_suppressed||fast_forward);
    return value || recomp_audio_aurora_discontinuity(rate);
}
extern "C" bool gcn_native_audio_host_present(void){return recomp_audio_aurora_present();}
extern "C" bool gcn_native_audio_host_pause(void){field_pacer.next_deadline=0;return recomp_audio_aurora_pause();}
extern "C" bool gcn_native_audio_host_discontinuity(uint32_t rate){field_pacer.next_deadline=0;return recomp_audio_aurora_discontinuity(rate);}
#ifdef RECOMP_AUDIO_AURORA_ROLLBACK
extern "C" void gcn_native_audio_host_replay(bool active,uint32_t rate){if(!active)field_pacer.next_deadline=0;recomp_audio_aurora_replay(active,rate);}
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
    const uint64_t deadline=retro_catchup_frame_deadline(&field_pacer,now,period,2);
    if(deadline>now)SDL_DelayPrecise(deadline-now);
}
