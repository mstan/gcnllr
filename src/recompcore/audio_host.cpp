/* SPDX-License-Identifier: GPL-3.0-or-later
 * Reuses pinned RecompCore's aurora_audio.cpp as a complete host-output
 * service. The associated audio globals are isolated from its title host.
 */
#include "gcnllr/native_audio_host.h"
#include "audio_host_private.hpp"
#include <SDL3/SDL.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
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
bool installed{},muted{},mute_output_device{},unpaced{},failed{},boot_suppressed{};
#ifdef GCNLLR_RECOMP_ROLLBACK
bool replaying{};
#endif
uint64_t producer_frames{},next_field_ns{};
uint64_t submit_ns{};
/* Buffer the GameCube AID's eight-frame transfers before entering SDL's
 * queue locks. A continuous 32 kHz stream submits at least every 2 ms. */
constexpr u32 submission_frames=64;
s16 pending_pcm[submission_frames*2]{};
u32 pending_frames{};
SDL_AudioStream* observed{};
std::atomic_uint64_t requested{},missing{},underruns{};
struct ShortAudioRequest {
    uint64_t time_ns;
    int additional;
    int total;
};
constexpr size_t short_request_capacity = 4096;
std::array<ShortAudioRequest,short_request_capacity> short_requests;
std::atomic_size_t short_request_count{};
const char* short_request_path{};
/* SDL reports the input bytes needed for the current output request. This
 * observer never supplies substitute data, advances guest time or changes
 * emulation. Resampling can slightly overestimate byte counts; event count
 * remains distinct from the donor's <10ms queue heuristic. */
void SDLCALL requested_data(void*,SDL_AudioStream*,int additional,int total) {
    if (total>0) requested.fetch_add(uint64_t(total),std::memory_order_relaxed);
    if (additional>0) {
        missing.fetch_add(uint64_t(additional),std::memory_order_relaxed);
        underruns.fetch_add(1,std::memory_order_relaxed);
        if (short_request_path) {
            const auto index=short_request_count.fetch_add(1,std::memory_order_relaxed);
            if (index<short_requests.size()) {
                const auto now=std::chrono::steady_clock::now().time_since_epoch();
                short_requests[index]={
                    uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(now).count()),
                    additional,total};
            }
        }
    }
}
void submit_pcm(const s16* samples,u32 frames) {
    if (!short_request_path) {
        aurora_backend_audio_push(samples,frames);
        return;
    }
    const auto start=std::chrono::steady_clock::now();
    aurora_backend_audio_push(samples,frames);
    submit_ns+=uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now()-start).count());
}
void submit_pending() {
    if (!pending_frames) return;
    submit_pcm(pending_pcm,pending_frames);
    pending_frames=0;
}
void push(const s16* samples,u32 frames) {
#ifdef GCNLLR_RECOMP_ROLLBACK
    if(replaying)return;
#endif
    if (!samples || !frames) return;
    producer_frames+=frames;
    if (boot_suppressed) return;
    if (frames>submission_frames-pending_frames) submit_pending();
    if (frames>=submission_frames) {
        submit_pcm(samples,frames);
        return;
    }
    std::memcpy(pending_pcm+2*pending_frames,samples,2*frames*sizeof(s16));
    pending_frames+=frames;
    if (pending_frames==submission_frames) submit_pending();
}
void set_rate(u32 rate) {
#ifdef GCNLLR_RECOMP_ROLLBACK
    if(replaying)return;
#endif
    const u32 next=rate==48000 ? 48000 : 32000;
    if (next==gx_aurora::g_audio_sample_rate) return;
    submit_pending();
    aurora_backend_audio_set_sample_rate(next);
}
}
extern "C" bool gcn_native_audio_host_unpaced(void) {return unpaced;}
extern "C" uint64_t gcn_native_audio_host_submit_ns(void) {return submit_ns;}
extern "C" bool gcn_native_audio_host_observe_stream(void* value) {
    auto* stream=static_cast<SDL_AudioStream*>(value);
    if (!stream) return true;
    if ((mute_output_device && !SDL_SetAudioStreamGain(stream,0.0f)) ||
        !SDL_SetAudioStreamGetCallback(stream,requested_data,nullptr)) {
        failed=true;
        return false;
    }
    observed=stream;
    return true;
}
extern "C" bool gcn_native_audio_host_start(bool silent,bool unlimited) {
    if (installed) return false;
    /* A process-local SDL hint is set before audio initialization. Owner
     * handoffs omit this flag and use their normal playback device. */
    const char* test_device = std::getenv("GCNLLR_TEST_MUTED_AUDIO_DEVICE");
    mute_output_device = silent && test_device && !std::strcmp(test_device,"1");
    if (silent && !mute_output_device && (SDL_WasInit(SDL_INIT_AUDIO) ||
        !SDL_SetHintWithPriority(SDL_HINT_AUDIO_DRIVER,"dummy",SDL_HINT_OVERRIDE))) return false;
    muted=silent;unpaced=unlimited;failed=false;boot_suppressed=false;producer_frames=0;pending_frames=0;observed=nullptr;
    requested=0;missing=0;underruns=0;next_field_ns=0;submit_ns=0;
    short_request_path=std::getenv("GCNLLR_AUDIO_HITCH_TRACE");
    if (short_request_path && !*short_request_path) short_request_path=nullptr;
    short_request_count=0;
    using namespace gx_aurora;
    g_audio_push_count=g_audio_throttle_count=g_audio_dropped_count=g_audio_dropped_frames=0;
    g_audio_low_log_push=g_audio_starved_count=g_audio_stretched_count=0;
    g_audio_sample_rate=32000;g_audio_playing=false;g_audio_discard=false;
    DolPlatformOps ops{};ops.audio_push=push;ops.audio_set_sample_rate=set_rate;
    dol_platform_install(&ops);installed=true;return true;
}
extern "C" void gcn_native_audio_host_suppress(bool suppressed) {
    boot_suppressed=suppressed;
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

extern "C" bool gcn_native_audio_host_present(void) {
    /* Drain a short tail even if the guest stops sending AID transfers. */
    submit_pending();
    using namespace gx_aurora;
    if (failed || unpaced || !g_audio_playing || !g_audio_stream) return !failed;

    /* Backpressure at the queue limit protects bounded audio latency. The VI
     * presentation deadline normally keeps the producer at the guest rate. */
    const int bytes_per_second = static_cast<int>(g_audio_sample_rate) * 2 * sizeof(s16);
    const int max_queued = bytes_per_second * g_audio_max_queue_ms / 1000;
    const int queued = SDL_GetAudioStreamQueued(g_audio_stream);
    if (queued > max_queued && !SDL_AudioStreamDevicePaused(g_audio_stream)) {
        ++g_audio_throttle_count;
        SDL_DelayPrecise(uint64_t(queued - max_queued) * 1000000000ull / bytes_per_second);
    }
    return true;
}
extern "C" bool gcn_native_audio_host_pause(void) {
    next_field_ns=0;
    using namespace gx_aurora;
    if (!g_audio_playing || !g_audio_stream) return !failed;
    if (!SDL_PauseAudioStreamDevice(g_audio_stream)) return false;
    // Keep queued PCM. The existing sink re-primes to its prebuffer size
    // before resuming the physical device on the next active guest push.
    g_audio_playing=false;
    return !failed;
}

extern "C" bool gcn_native_audio_host_discontinuity(uint32_t sample_rate) {
    pending_frames=0;
    next_field_ns=0;
    auto* stream=gx_aurora::g_audio_stream;
    if(stream && !SDL_ClearAudioStream(stream))return false;
    set_rate(sample_rate);
    return !failed;
}
#ifdef GCNLLR_RECOMP_ROLLBACK
extern "C" void gcn_native_audio_host_replay(bool active,uint32_t restored_sample_rate) {
    replaying=active;
    if(active) {
        submit_pending();
    } else {
        next_field_ns=0;
        set_rate(restored_sample_rate);
    }
}
#endif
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
    dol_platform_reset();submit_pending();gx_aurora::close_audio_capture();
    if (gx_aurora::g_audio_stream) SDL_DestroyAudioStream(gx_aurora::g_audio_stream);
    gx_aurora::g_audio_stream=nullptr;gx_aurora::g_audio_playing=false;observed=nullptr;
    SDL_QuitSubSystem(SDL_INIT_AUDIO);installed=false;
    if (short_request_path) {
        if (auto* trace=std::fopen(short_request_path,"wx")) {
            std::fputs("time_ns,additional_bytes,total_bytes\n",trace);
            const auto count=short_request_count.load(std::memory_order_relaxed);
            for (size_t i=0;i<count && i<short_requests.size();++i) {
                const auto& row=short_requests[i];
                std::fprintf(trace,"%llu,%d,%d\n",static_cast<unsigned long long>(row.time_ns),row.additional,row.total);
            }
            std::fclose(trace);
            if (count>short_requests.size())
                std::fprintf(stderr,"[audio-trace] dropped %zu short requests\n",count-short_requests.size());
        }
        short_request_path=nullptr;
    }
}
