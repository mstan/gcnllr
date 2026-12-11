/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_FRAME_COST_H
#define GCNLLR_FRAME_COST_H
#include "gcnllr/recompcore_frame_cost.h"
#if GCNLLR_DEVELOPMENT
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

static inline void gcn_frame_mark(GcnFrameCostRing* ring,GcnFieldMarkKind kind,
                                  uint64_t guest_cycles,uint64_t value) {
    if(!ring || !ring->ticks_per_second)return;
    GcnFieldMarks* marks=&ring->timeline.marks[kind];
    const uint64_t at=marks->count++%GCN_FIELD_MARK_CAPACITY;
    marks->latest[at]=(GcnFieldMark){guest_cycles,gcn_frame_ns(ring,gcn_frame_now()),value};
}

static inline void gcn_frame_field_edge(GcnFrameCostRing* ring,uint64_t guest_cycles,
                                        uint32_t address,uint64_t generation) {
    if(!ring || !ring->ticks_per_second)return;
    ring->timeline.field_cycles=guest_cycles;
    ring->timeline.field_time_ns=gcn_frame_ns(ring,gcn_frame_now());
    ring->timeline.field_xfb_address=address;
    ring->timeline.field_xfb_generation=generation;
}

/* Add the later active-video latch to its already-published retrace record.
 * Never redefine the physical copy count sampled at the retrace boundary. */
static inline void gcn_frame_scanout(GcnFrameCostRing* ring,uint64_t field,uint64_t cycles,
        uint32_t address,uint64_t generation,uint64_t token,uint64_t copies) {
    if(!ring || !ring->ticks_per_second)return;
    GcnFrameCost* sample=&ring->samples[field%GCN_FRAME_COST_CAPACITY];
    if(sample->field!=field)return;
    GcnFieldTimeline* timeline=&sample->timeline;
    timeline->scanout_cycles=cycles;
    timeline->scanout_time_ns=gcn_frame_ns(ring,gcn_frame_now());
    timeline->scanout_xfb_address=address;
    timeline->scanout_xfb_generation=generation;
    timeline->scanout_token=token;
    timeline->scanout_display_copies=copies-ring->scanout_copy_cursor;
    ring->scanout_copy_cursor=copies;
}

static inline void gcn_frame_publish(GcnFrameCostRing* ring,uint64_t field,
                                     uint64_t xfb_generation,GcnFrameWork work) {
    gcn_frame_account(ring);
    GcnFrameCost* sample=&ring->samples[field%GCN_FRAME_COST_CAPACITY];
    sample->field=field;
    sample->time_ns=gcn_frame_ns(ring,ring->cursor);
    sample->xfb_generation=xfb_generation;
    sample->timeline=ring->timeline;
    ring->timeline=(GcnFieldTimeline){0};
    for(unsigned phase=0;phase<GCN_FRAME_PHASE_COUNT;phase++) {
        sample->phase_ns[phase]=gcn_frame_ns(ring,ring->ticks[phase]);
        ring->ticks[phase]=0;
    }
    const GcnFrameWork* prev=&ring->work_cursor;
    sample->disc_io_ns=gcn_frame_ns(ring,work.disc_io_ticks-prev->disc_io_ticks);
    sample->work=(GcnFrameWork){
        .fifo_bytes=work.fifo_bytes-prev->fifo_bytes,
        .draws=work.draws-prev->draws,
        .display_copies=work.display_copies-prev->display_copies,
        .texture_copies=work.texture_copies-prev->texture_copies,
        .resident_materializations=work.resident_materializations-prev->resident_materializations,
        .gx_readback_ns=work.gx_readback_ns-prev->gx_readback_ns,
        .disc_io_ticks=work.disc_io_ticks-prev->disc_io_ticks,
        .audio_submit_ns=work.audio_submit_ns-prev->audio_submit_ns,
        .sampled_resumes=work.sampled_resumes-prev->sampled_resumes,
        .resume_sample_ns=work.resume_sample_ns-prev->resume_sample_ns,
    };
    for(unsigned event=0;event<GCN_RESUME_EVENT_COUNT;event++)
        sample->work.native_resume[event]=work.native_resume[event]-prev->native_resume[event];
    ring->work_cursor=work;
    ring->last_field=field;
}
#else
static inline uint64_t gcn_frame_now(void) { return 0; }
static inline void gcn_frame_cost_init(GcnFrameCostRing* ring) { (void)ring; }
static inline void gcn_frame_account(GcnFrameCostRing* ring) { (void)ring; }
static inline GcnFramePhase gcn_frame_phase(GcnFrameCostRing* ring,GcnFramePhase phase) {
    (void)ring;(void)phase;return GCN_FRAME_HOST;
}
static inline uint64_t gcn_frame_ns(const GcnFrameCostRing* ring,uint64_t ticks) {
    (void)ring;(void)ticks;return 0;
}
static inline void gcn_frame_mark(GcnFrameCostRing* ring,GcnFieldMarkKind kind,
                                  uint64_t guest_cycles,uint64_t value) {
    (void)ring;(void)kind;(void)guest_cycles;(void)value;
}
static inline void gcn_frame_field_edge(GcnFrameCostRing* ring,uint64_t guest_cycles,
                                        uint32_t address,uint64_t generation) {
    (void)ring;(void)guest_cycles;(void)address;(void)generation;
}
static inline void gcn_frame_scanout(GcnFrameCostRing* ring,uint64_t field,uint64_t cycles,
        uint32_t address,uint64_t generation,uint64_t token,uint64_t copies) {
    (void)ring;(void)field;(void)cycles;(void)address;(void)generation;(void)token;(void)copies;
}
static inline void gcn_frame_publish(GcnFrameCostRing* ring,uint64_t field,
                                   uint64_t xfb_generation,GcnFrameWork work) {
    (void)ring;(void)field;(void)xfb_generation;(void)work;
}
#endif
#endif
