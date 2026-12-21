/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_FRAME_COST_H
#define GCNLLR_FRAME_COST_H
#include "gcnllr/recompcore_frame_cost.h"
#include "gcnllr/hitch_ring.h"
#include <string.h>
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

/* Query the calling thread only. Unsupported hosts leave the optional CPU
 * observations at zero. Cycle counts are independent of elapsed QPC ticks. */
static inline uint64_t gcn_main_cycles(void) {
#ifdef _WIN32
    ULONG64 cycles=0;
    if(QueryThreadCycleTime(GetCurrentThread(),&cycles))return cycles;
#endif
    return 0;
}
/* Reference ticks include descheduling and are not thread CPU cycles.
 * Keep the actual thread counter separately, sampled at phase boundaries. */
#if defined(__x86_64__) || defined(_M_X64)
#ifdef _MSC_VER
#include <intrin.h>
#else
#include <x86intrin.h>
#endif
static inline uint64_t gcn_reference_cycles(void) { return __rdtsc(); }
#else
static inline uint64_t gcn_reference_cycles(void) { return 0; }
#endif
static inline uint32_t gcn_main_switches(void) {
#ifdef _WIN32
    /* ThreadSystemThreadInformation (40), SYSTEM_THREAD_INFORMATION.
     * Optional on older Windows. Do not enumerate threads at each field. */
    typedef LONG (NTAPI *Query)(HANDLE,ULONG,void*,ULONG,ULONG*);
    typedef struct {
        LARGE_INTEGER kernel,user,created;
        ULONG wait;
        void *start,*process,*thread;
        LONG priority,base;
        ULONG switches,state,reason;
    } Info;
    static Query query;
    static int tried;
    if(!tried) {
        query=(Query)(uintptr_t)GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"NtQueryInformationThread");
        tried=1;
    }
    Info info={0};
    if(query && query(GetCurrentThread(),40,&info,sizeof(info),NULL)>=0)return info.switches;
#endif
    return 0;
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
    ring->cycle_cursor=gcn_reference_cycles();
    ring->thread_cursor=ring->main_cursor=gcn_main_cycles();
    ring->switch_cursor=gcn_main_switches();
}

static inline void gcn_frame_account(GcnFrameCostRing* ring) {
    const uint64_t now=gcn_frame_now();
    const uint64_t main=gcn_main_cycles();
    if(ring->main_cursor && main>=ring->main_cursor)ring->main_cycles[ring->phase]+=main-ring->main_cursor;
    ring->main_cursor=main;
    const uint64_t cycles=gcn_reference_cycles();
    if(ring->cycle_cursor && cycles>=ring->cycle_cursor)
        ring->phase_cycles[ring->phase]+=cycles-ring->cycle_cursor;
    ring->cycle_cursor=cycles;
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
        ++ring->phase_switches;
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

/* Dropped-frame classification; the definition is beside
 * GcnDisplayCopyTracker in gcnllr/recompcore_frame_cost.h. */
static inline int gcn_display_overlaps(GcnDisplayRange a,GcnDisplayRange b) {
    return (uint64_t)a.address<(uint64_t)b.address+b.bytes &&
           (uint64_t)b.address<(uint64_t)a.address+a.bytes;
}
static inline int gcn_display_scanned(const GcnDisplayCopyTracker* t,GcnDisplayRange range) {
    for(uint32_t i=0;i<t->framebuffer_count;++i)
        if(gcn_display_overlaps(t->framebuffers[i],range))return 1;
    return 0;
}

/* A guest display copy completed into [address, address+bytes). */
static inline void gcn_frame_display_copy(GcnFrameCostRing* ring,uint32_t address,uint32_t bytes) {
    if(!ring || !bytes)return;
    GcnDisplayCopyTracker* t=&ring->display;
    const GcnDisplayRange range={address&0x1FFFFFFFu,bytes};
    const uint64_t now=gcn_hitch_now_ns();
    uint32_t kept=0;
    for(uint32_t i=0;i<t->pending_count;++i) {
        GcnPendingDisplayCopy pending=t->pending[i];
        if(!gcn_display_overlaps(pending.range,range)) {t->pending[kept++]=pending;continue;}
        /* A frame may be assembled from several copies whose rows overlap
         * (the IPL copies 226 rows, then the next strip from row 224). Only
         * bytes this copy replaced are lost; the pending copy is a dropped
         * frame once newer copies have replaced every byte of it. */
        const uint64_t begin=pending.range.address,end=begin+pending.range.bytes;
        const uint64_t over_begin=range.address,over_end=over_begin+range.bytes;
        if(over_begin>begin || over_end<end) {
            if(over_begin<=begin)pending.range=(GcnDisplayRange){(uint32_t)over_end,(uint32_t)(end-over_end)};
            else if(over_end>=end)pending.range.bytes=(uint32_t)(over_begin-begin);
            /* An interior overwrite leaves visible bytes on both sides. The
             * span is kept whole: that can only miss a later drop, never
             * invent one. */
            t->pending[kept++]=pending;
            continue;
        }
        if(t->replaying || !gcn_display_scanned(t,pending.range))continue;
        ++t->dropped;
        ++ring->timeline.dropped_display_copies;
        /* key: ordinal of the lost copy; detail: its destination. */
        gcn_hitch_record(GCN_HITCH_HELD_FIELD,pending.range.address,pending.sequence,
            pending.time_ns,now,0);
    }
    t->pending_count=kept;
    if(t->pending_count==GCN_PENDING_DISPLAY_COPIES) {
        /* Forget the oldest unclassified copy; never guess that it dropped. */
        for(uint32_t i=1;i<t->pending_count;++i)t->pending[i-1]=t->pending[i];
        --t->pending_count;
    }
    t->pending[t->pending_count++]=(GcnPendingDisplayCopy){.sequence=++t->completed,.time_ns=now,.range=range};
}

/* The VI began scanning [address, address+bytes) as active video. */
static inline void gcn_frame_display_scanout(GcnFrameCostRing* ring,uint32_t address,uint32_t bytes) {
    if(!ring || !bytes)return;
    GcnDisplayCopyTracker* t=&ring->display;
    const GcnDisplayRange range={address&0x1FFFFFFFu,bytes};
    uint32_t at=0;
    while(at<t->framebuffer_count &&
          (t->framebuffers[at].address!=range.address || t->framebuffers[at].bytes!=range.bytes))++at;
    if(at==t->framebuffer_count) {
        if(t->framebuffer_count<GCN_SCANNED_FRAMEBUFFERS)++t->framebuffer_count;
        else at=GCN_SCANNED_FRAMEBUFFERS-1;
    }
    for(;at>0;--at)t->framebuffers[at]=t->framebuffers[at-1];
    t->framebuffers[0]=range;
    uint32_t kept=0;
    for(uint32_t i=0;i<t->pending_count;++i)
        if(!gcn_display_overlaps(t->pending[i].range,range))t->pending[kept++]=t->pending[i];
    t->pending_count=kept;
}

/* A restored checkpoint has no record of which copies were shown. Forgetting
 * them can only miss a drop, never invent one. */
static inline void gcn_frame_display_reset(GcnFrameCostRing* ring) {
    if(ring)ring->display.pending_count=0;
}

static inline void gcn_frame_publish(GcnFrameCostRing* ring,uint64_t field,
                                     uint64_t xfb_generation,GcnFrameWork work) {
    gcn_frame_account(ring);
    GcnFrameCost* sample=&ring->samples[field%GCN_FRAME_COST_CAPACITY];
    sample->field=field;
    sample->time_ns=gcn_frame_ns(ring,ring->cursor);
    sample->xfb_generation=xfb_generation;
#ifdef _WIN32
    sample->processor=GetCurrentProcessorNumber();
#endif
    const uint32_t switches=gcn_main_switches();
    sample->context_switches=switches>=ring->switch_cursor ? switches-ring->switch_cursor : 0;
    ring->switch_cursor=switches;
    const uint64_t thread=ring->main_cursor;
    sample->thread_cycles=thread>=ring->thread_cursor ? thread-ring->thread_cursor : 0;
    ring->thread_cursor=thread;
    sample->timeline=ring->timeline;
    ring->timeline=(GcnFieldTimeline){0};
    for(unsigned phase=0;phase<GCN_FRAME_PHASE_COUNT;phase++) {
        sample->phase_ns[phase]=gcn_frame_ns(ring,ring->ticks[phase]);
        sample->main_cycles[phase]=ring->main_cycles[phase];
        ring->main_cycles[phase]=0;
        sample->phase_cycles[phase]=ring->phase_cycles[phase];
        ring->phase_cycles[phase]=0;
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
    {
        _Static_assert(sizeof(GcnFrameStageCounters)%sizeof(uint64_t)==0,"stage counter layout");
        const uint64_t* after=(const uint64_t*)&work.stage;
        const uint64_t* before=(const uint64_t*)&prev->stage;
        uint64_t* delta=(uint64_t*)&sample->work.stage;
        for(size_t i=0;i<sizeof(GcnFrameStageCounters)/sizeof(uint64_t);++i)
            delta[i]=after[i]>=before[i] ? after[i]-before[i] : 0;
    }
    ring->work_cursor=work;
    ring->last_field=field;
}
/* Published names: the eleven top-level buckets (sub-phases folded into
 * their parent, so these keep their meaning and sum to wall) and the split. */
static const char* const gcn_frame_top_keys[GCN_FRAME_TOP_PHASE_COUNT]={"host_ns","guest_ns","device_ns",
    "gx_ns","gx_drain_ns","copy_ns","present_ns","audio_present_ns","debug_ns","pacing_ns","netplay_ns"};
static const char* const gcn_frame_split_keys[GCN_FRAME_PHASE_COUNT]={"host_ns","guest_cpu_ns","device_ns",
    "gx_ns","gx_drain_ns","copy_ns","present_aurora_ns","audio_present_ns","debug_ns","pacing_ns","netplay_ns",
    "link_ns","link_advance_ns","field_service_ns","handheld_advance_ns","handheld_draw_ns","handheld_audio_ns"};
static const char* const gcn_frame_stage_names[]={
#define GCN_FRAME_COUNTER_NAME(name) #name,
    GCN_FRAME_STAGE_COUNTERS(GCN_FRAME_COUNTER_NAME)
#undef GCN_FRAME_COUNTER_NAME
};
enum { GCN_FRAME_STAGE_NAMED=sizeof(gcn_frame_stage_names)/sizeof(*gcn_frame_stage_names) };
_Static_assert(GCN_FRAME_STAGE_NAMED*sizeof(uint64_t)+2*GCN_HITCH_CAUSE_COUNT*sizeof(uint64_t)==
               sizeof(GcnFrameStageCounters),"every stage counter is named");
static inline void gcn_frame_top_phases(const GcnFrameCost* s,uint64_t out[GCN_FRAME_TOP_PHASE_COUNT]) {
    for(unsigned phase=0;phase<GCN_FRAME_TOP_PHASE_COUNT;++phase)out[phase]=0;
    for(unsigned phase=0;phase<GCN_FRAME_PHASE_COUNT;++phase)
        out[gcn_frame_parent((GcnFramePhase)phase)]+=s->phase_ns[phase];
}
static inline void gcn_frame_stage_dump(FILE* file,const GcnFrameStageCounters* stage) {
    const uint64_t* values=(const uint64_t*)stage;
    bool first=true;
    fputs("{",file);
    for(unsigned i=0;i<GCN_FRAME_STAGE_NAMED;++i) {
        if(!values[i])continue;
        fprintf(file,"%s\"%s\":%llu",first?"":",",gcn_frame_stage_names[i],(unsigned long long)values[i]);
        first=false;
    }
    for(unsigned cause=0;cause<GCN_HITCH_CAUSE_COUNT;++cause) {
        if(!stage->spans[cause])continue;
        fprintf(file,"%s\"span_%s_ns\":%llu,\"span_%s_count\":%llu",first?"":",",
            gcn_hitch_cause_name(cause),(unsigned long long)stage->span_ns[cause],
            gcn_hitch_cause_name(cause),(unsigned long long)stage->spans[cause]);
        first=false;
    }
    fputs("}",file);
}
static inline void gcn_frame_cost_dump(FILE* file,const GcnFrameCostRing* ring) {
    if(!file || !ring)return;
    const uint64_t last=ring->last_field;
    const uint64_t oldest=last>=GCN_FRAME_COST_CAPACITY?last-GCN_FRAME_COST_CAPACITY+1:1;
    fprintf(file,"{\"version\":1,\"stage_version\":1,\"timeline_version\":%d,\"first_available\":%llu,\"last_available\":%llu,"
        "\"dropped_display_copies\":%llu,\"display_copies_completed\":%llu,"
        "\"definitions\":{\"display_copies\":\"display copies completed between two retrace boundaries; 0 then 2 is phase drift, not a dropped frame\","
        "\"timeline.scanout_display_copies\":\"display copies completed between two active-video scanouts\","
        "\"timeline.dropped_display_copies\":\"display copies entirely overwritten in a scanned framebuffer before any scanout showed them (dropped frames), detected in this retrace interval\","
        "\"split\":\"every host phase without folding; guest_ns = guest_cpu_ns, device_ns = split.device_ns + link_ns + link_advance_ns, present_ns = present_aurora_ns + field_service_ns + handheld_advance_ns + handheld_draw_ns + handheld_audio_ns\","
        "\"stage\":\"per-field deltas of always-on work counters; zero values omitted\"},"
        "\"samples\":[",
        GCN_FRAME_TIMELINE_VERSION,(unsigned long long)oldest,(unsigned long long)last,
        (unsigned long long)ring->display.dropped,(unsigned long long)ring->display.completed);
    bool first=true;
    for(uint64_t field=oldest;field<=last;++field) {
        const GcnFrameCost* s=&ring->samples[field%GCN_FRAME_COST_CAPACITY];
        if(s->field!=field)continue;
        fprintf(file,"%s{\"field\":%llu,\"time_ns\":%llu,\"xfb_generation\":%llu,\"disc_io_ns\":%llu,\"draws\":%llu,\"display_copies\":%llu,\"texture_copies\":%llu,\"gx_readback_ns\":%llu",
            first?"":",",(unsigned long long)s->field,(unsigned long long)s->time_ns,
            (unsigned long long)s->xfb_generation,(unsigned long long)s->disc_io_ns,
            (unsigned long long)s->work.draws,(unsigned long long)s->work.display_copies,
            (unsigned long long)s->work.texture_copies,(unsigned long long)s->work.gx_readback_ns);
        uint64_t top[GCN_FRAME_TOP_PHASE_COUNT];
        gcn_frame_top_phases(s,top);
        for(unsigned phase=0;phase<GCN_FRAME_TOP_PHASE_COUNT;++phase)
            fprintf(file,",\"%s\":%llu",gcn_frame_top_keys[phase],(unsigned long long)top[phase]);
        fputs(",\"split\":{",file);
        for(unsigned phase=0;phase<GCN_FRAME_PHASE_COUNT;++phase)
            fprintf(file,"%s\"%s\":%llu",phase?",":"",gcn_frame_split_keys[phase],(unsigned long long)s->phase_ns[phase]);
        fprintf(file,"},\"processor\":%u,\"context_switches\":%u,\"main_cycles\":{\"thread_total\":%llu",
                s->processor,s->context_switches,(unsigned long long)s->thread_cycles);
        for(unsigned phase=0;phase<GCN_FRAME_PHASE_COUNT;++phase) {
            const char* key=gcn_frame_split_keys[phase];
            fprintf(file,",\"%.*s\":%llu",(int)strlen(key)-3,key,(unsigned long long)s->main_cycles[phase]);
        }
        fputs("},\"reference_cycles\":{",file);
        for(unsigned phase=0;phase<GCN_FRAME_PHASE_COUNT;++phase) {
            const char* key=gcn_frame_split_keys[phase];
            fprintf(file,"%s\"%.*s\":%llu",phase?",":"",(int)strlen(key)-3,key,
                    (unsigned long long)s->phase_cycles[phase]);
        }
        fputs("},\"stage\":",file);
        gcn_frame_stage_dump(file,&s->work.stage);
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
#if GCN_FRAME_TIMELINE_VERSION >= 3
        fprintf(file,",\"dropped_display_copies\":%llu",(unsigned long long)s->timeline.dropped_display_copies);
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
