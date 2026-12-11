/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_FRAME_COST_H
#define GCNLLR_FRAME_COST_H
#include "gcnllr/recompcore_frame_cost.h"
#include "gcnllr/hitch_ring.h"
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
static inline void gcn_frame_cost_dump(FILE* file,const GcnFrameCostRing* ring) {
    if(!file || !ring)return;
    const uint64_t last=ring->last_field;
    const uint64_t oldest=last>=GCN_FRAME_COST_CAPACITY?last-GCN_FRAME_COST_CAPACITY+1:1;
    static const char* keys[]={"host_ns","guest_ns","device_ns","gx_ns","gx_drain_ns",
        "copy_ns","present_ns","audio_present_ns","debug_ns","pacing_ns","netplay_ns"};
    fprintf(file,"{\"version\":1,\"first_available\":%llu,\"last_available\":%llu,\"samples\":[",
        (unsigned long long)oldest,(unsigned long long)last);
    bool first=true;
    for(uint64_t field=oldest;field<=last;++field) {
        const GcnFrameCost* s=&ring->samples[field%GCN_FRAME_COST_CAPACITY];
        if(s->field!=field)continue;
        fprintf(file,"%s{\"field\":%llu,\"time_ns\":%llu,\"xfb_generation\":%llu,\"disc_io_ns\":%llu,\"draws\":%llu,\"display_copies\":%llu,\"texture_copies\":%llu,\"gx_readback_ns\":%llu",
            first?"":",",(unsigned long long)s->field,(unsigned long long)s->time_ns,
            (unsigned long long)s->xfb_generation,(unsigned long long)s->disc_io_ns,
            (unsigned long long)s->work.draws,(unsigned long long)s->work.display_copies,
            (unsigned long long)s->work.texture_copies,(unsigned long long)s->work.gx_readback_ns);
        for(unsigned phase=0;phase<GCN_FRAME_PHASE_COUNT;++phase)
            fprintf(file,",\"%s\":%llu",keys[phase],(unsigned long long)s->phase_ns[phase]);
#ifdef GCN_FRAME_TIMELINE_VERSION
        static const char* kinds[]={"display_copy","vi_irq","ai_irq","dsp_irq"};
        fprintf(file,",\"timeline\":{\"field_cycles\":%llu,\"field_time_ns\":%llu,\"field_xfb_address\":%u,\"field_xfb_generation\":%llu",
            (unsigned long long)s->timeline.field_cycles,(unsigned long long)s->timeline.field_time_ns,
            s->timeline.field_xfb_address,(unsigned long long)s->timeline.field_xfb_generation);
#if GCN_FRAME_TIMELINE_VERSION >= 2
        fprintf(file,",\"scanout_cycles\":%llu,\"scanout_time_ns\":%llu,\"scanout_xfb_address\":%u,\"scanout_xfb_generation\":%llu,\"scanout_token\":%llu,\"scanout_display_copies\":%llu",
            (unsigned long long)s->timeline.scanout_cycles,(unsigned long long)s->timeline.scanout_time_ns,
            s->timeline.scanout_xfb_address,(unsigned long long)s->timeline.scanout_xfb_generation,
            (unsigned long long)s->timeline.scanout_token,(unsigned long long)s->timeline.scanout_display_copies);
#endif
        for(unsigned kind=0;kind<GCN_FIELD_MARK_KIND_COUNT;++kind) {
            const GcnFieldMarks* marks=&s->timeline.marks[kind];
            const uint64_t first_mark=marks->count>GCN_FIELD_MARK_CAPACITY?marks->count-GCN_FIELD_MARK_CAPACITY:0;
            fprintf(file,",\"%s\":{\"count\":%llu,\"events\":[",kinds[kind],(unsigned long long)marks->count);
            for(uint64_t i=first_mark;i<marks->count;++i) {
                const GcnFieldMark* mark=&marks->latest[i%GCN_FIELD_MARK_CAPACITY];
                fprintf(file,"%s{\"guest_cycles\":%llu,\"time_ns\":%llu,\"value\":%llu}",i==first_mark?"":",",
                    (unsigned long long)mark->guest_cycles,(unsigned long long)mark->time_ns,(unsigned long long)mark->value);
            }
            fputs("]}",file);
        }
        fputc('}',file);
#endif
        fputc('}',file);first=false;
    }
    fputs("]}\n",file);
}
#endif
