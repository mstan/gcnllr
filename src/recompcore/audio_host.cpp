/* SPDX-License-Identifier: GPL-3.0-or-later
 * Reuses pinned RecompCore's aurora_audio.cpp as a complete host-output
 * service. The associated audio globals are isolated from its title host.
 */
#include "gcnllr/native_audio_host.h"
#include "audio_host_private.hpp"
#include <SDL3/SDL.h>
#include <atomic>
#include <cstring>

namespace gx_aurora {
bool g_audio_queue_log=false;
unsigned long long g_audio_push_count{},g_audio_throttle_count{};
unsigned long long g_audio_dropped_count{},g_audio_dropped_frames{};
unsigned long long g_audio_low_log_push{},g_audio_starved_count{},g_audio_stretched_count{};
std::atomic_bool g_audio_discard{false};
u32 g_audio_sample_rate=32000;
SDL_AudioStream* g_audio_stream{};
bool g_audio_playing{};
int g_audio_prebuffer_ms=40,g_audio_max_queue_ms=250;
}
namespace {
bool installed{},muted{},unpaced{},failed{};
uint64_t producer_frames{};
SDL_AudioStream* observed{};
std::atomic_uint64_t requested{},missing{},underruns{};
/* SDL reports the input bytes needed for the current output request. This
 * observer never supplies substitute data, advances guest time or changes
 * emulation. Resampling can slightly overestimate byte counts; event count
 * remains distinct from the donor's <10ms queue heuristic. */
void SDLCALL requested_data(void*,SDL_AudioStream*,int additional,int total) {
    if (total>0) requested.fetch_add(uint64_t(total),std::memory_order_relaxed);
    if (additional>0) {
        missing.fetch_add(uint64_t(additional),std::memory_order_relaxed);
        underruns.fetch_add(1,std::memory_order_relaxed);
    }
}
void push(const s16* samples,u32 frames) {
    producer_frames+=frames;
    aurora_backend_audio_push(samples,frames);
}
}
extern "C" bool gcn_native_audio_host_unpaced(void) {return unpaced;}
extern "C" void gcn_native_audio_host_observe_stream(void* value) {
    auto* stream=static_cast<SDL_AudioStream*>(value);
    if (!stream) return;
    if (!SDL_SetAudioStreamGetCallback(stream,requested_data,nullptr)) {failed=true;return;}
    observed=stream;
}
extern "C" bool gcn_native_audio_host_start(bool silent,bool unlimited) {
    if (installed) return false;
    /* A process-local SDL hint is set before audio initialization. Owner
     * handoffs omit this flag and use their normal playback device. */
    if (silent && (SDL_WasInit(SDL_INIT_AUDIO) ||
        !SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER,"dummy",SDL_HINT_OVERRIDE))) return false;
    muted=silent;unpaced=unlimited;failed=false;producer_frames=0;observed=nullptr;
    requested=0;missing=0;underruns=0;
    using namespace gx_aurora;
    g_audio_push_count=g_audio_throttle_count=g_audio_dropped_count=g_audio_dropped_frames=0;
    g_audio_low_log_push=g_audio_starved_count=g_audio_stretched_count=0;
    g_audio_sample_rate=32000;g_audio_playing=false;g_audio_discard=false;
    DolPlatformOps ops{};ops.audio_push=push;ops.audio_set_sample_rate=aurora_backend_audio_set_sample_rate;
    dol_platform_install(&ops);installed=true;return true;
}
extern "C" GcnNativeAudioHostStats gcn_native_audio_host_stats(void) {
    using namespace gx_aurora;
    GcnNativeAudioHostStats result{};
    result.producer_frames=producer_frames;result.requested_bytes=requested.load(std::memory_order_relaxed);
    result.missing_bytes=missing.load(std::memory_order_relaxed);result.underrun_requests=underruns.load(std::memory_order_relaxed);
    result.pushes=g_audio_push_count;result.dropped_frames=g_audio_dropped_frames;
    result.low_queue_pushes=g_audio_starved_count;result.stretched_pushes=g_audio_stretched_count;
    result.sample_rate=g_audio_sample_rate;result.playing=g_audio_playing;result.failed=failed;result.muted=muted;
    if (const char* driver=SDL_GetCurrentAudioDriver()) {
        std::strncpy(result.driver,driver,sizeof(result.driver)-1);
        if (!std::strcmp(driver,"dummy")) result.muted=true;
    }
    const int bytes=g_audio_stream ? SDL_GetAudioStreamQueued(g_audio_stream) : 0;
    if (bytes>0) result.queued_bytes=uint32_t(bytes);
    return result;
}
extern "C" void gcn_native_audio_host_stop(void) {
    if (!installed) return;
    dol_platform_reset();gx_aurora::close_audio_capture();
    if (gx_aurora::g_audio_stream) SDL_DestroyAudioStream(gx_aurora::g_audio_stream);
    gx_aurora::g_audio_stream=nullptr;gx_aurora::g_audio_playing=false;observed=nullptr;
    SDL_QuitSubSystem(SDL_INIT_AUDIO);installed=false;
}
