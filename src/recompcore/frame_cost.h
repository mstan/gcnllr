/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_FRAME_COST_H
#define GCNLLR_FRAME_COST_H
#include "gcnllr/recompcore_frame_cost.h"
#ifndef _WIN32
#include <time.h>
#else
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

static inline uint64_t gcn_frame_now(void) {
#ifdef _WIN32
    LARGE_INTEGER clock;
    QueryPerformanceCounter(&clock);
    return (uint64_t)clock.QuadPart;
#else
    struct timespec clock;
    clock_gettime(CLOCK_MONOTONIC, &clock);
    return (uint64_t)clock.tv_sec * 1000000000ull + (uint64_t)clock.tv_nsec;
#endif
}

static inline void gcn_frame_cost_init(GcnFrameCostRing* ring) {
#ifdef _WIN32
    LARGE_INTEGER frequency;
    QueryPerformanceFrequency(&frequency);
    ring->ticks_per_second=(uint64_t)frequency.QuadPart;
#else
    ring->ticks_per_second=1000000000ull;
#endif
    ring->cursor=gcn_frame_now();
}

static inline void gcn_frame_account(GcnFrameCostRing* ring) {
    const uint64_t now=gcn_frame_now();
    ring->ticks[ring->phase]+=now-ring->cursor;
    ring->cursor=now;
}

/* Scoped phase changes charge the previous owner once, even when a device
 * is serviced inside guest execution. A null ring supports standalone GX. */
static inline GcnFramePhase gcn_frame_phase(GcnFrameCostRing* ring,GcnFramePhase phase) {
    if(!ring)return GCN_FRAME_HOST;
    const GcnFramePhase previous=ring->phase;
    if(previous!=phase) {
        gcn_frame_account(ring);
        ring->phase=phase;
    }
    return previous;
}

static inline uint64_t gcn_frame_ns(const GcnFrameCostRing* ring,uint64_t ticks) {
    return (ticks/ring->ticks_per_second)*1000000000ull +
           (ticks%ring->ticks_per_second)*1000000000ull/ring->ticks_per_second;
}

static inline void gcn_frame_publish(GcnFrameCostRing* ring,uint64_t field,
                                     uint64_t xfb_generation,GcnFrameWork work) {
    gcn_frame_account(ring);
    GcnFrameCost* sample=&ring->samples[field%GCN_FRAME_COST_CAPACITY];
    sample->field=field;
    sample->xfb_generation=xfb_generation;
    for(unsigned phase=0;phase<GCN_FRAME_PHASE_COUNT;phase++) {
        sample->phase_ns[phase]=gcn_frame_ns(ring,ring->ticks[phase]);
        ring->ticks[phase]=0;
    }
    const GcnFrameWork* prev=&ring->work_cursor;
    sample->work=(GcnFrameWork){
        work.fifo_bytes-prev->fifo_bytes,
        work.draws-prev->draws,
        work.display_copies-prev->display_copies,
        work.texture_copies-prev->texture_copies,
        work.resident_materializations-prev->resident_materializations,
        work.gx_readback_ns-prev->gx_readback_ns,
    };
    ring->work_cursor=work;
    ring->last_field=field;
}
#endif
