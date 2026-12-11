/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_RECOMPCORE_FRAME_COST_H
#define GCNLLR_RECOMPCORE_FRAME_COST_H
#include <stdint.h>
#define GCN_FRAME_TIMELINE_VERSION 2

typedef enum GcnFramePhase {
    GCN_FRAME_HOST,
    GCN_FRAME_GUEST,
    GCN_FRAME_DEVICE,
    GCN_FRAME_GX,
    GCN_FRAME_GX_DRAIN,
    GCN_FRAME_COPY,
    GCN_FRAME_PRESENT,
    GCN_FRAME_AUDIO_PRESENT,
    GCN_FRAME_DEBUG,
    GCN_FRAME_PACING,
    GCN_FRAME_NETPLAY,
    GCN_FRAME_PHASE_COUNT
} GcnFramePhase;

typedef enum GcnNativeResumeEvent {
    GCN_RESUME_THREAD_SAVE,
    GCN_RESUME_RFI_INTERRUPT,
    GCN_RESUME_SELF_SAVED,
    GCN_RESUME_SELF_INTERRUPT,
    GCN_RESUME_AFTER_FIBER_SWITCH,
    GCN_RESUME_FOREIGN_INTERRUPT,
    GCN_RESUME_EVENT_COUNT
} GcnNativeResumeEvent;

typedef struct GcnFrameWork {
    uint64_t fifo_bytes, draws, display_copies, texture_copies;
    uint64_t resident_materializations, gx_readback_ns, disc_io_ticks, audio_submit_ns;
    uint64_t native_resume[GCN_RESUME_EVENT_COUNT];
    uint64_t sampled_resumes, resume_sample_ns;
} GcnFrameWork;

/* Guest ordering observations belong to the same field record as host costs.
 * Keep the most recent four edges of each kind; count exposes any truncation. */
enum { GCN_FIELD_MARK_CAPACITY = 4 };
typedef enum GcnFieldMarkKind {
    GCN_FIELD_DISPLAY_COPY, GCN_FIELD_VI_IRQ, GCN_FIELD_AI_IRQ, GCN_FIELD_DSP_IRQ,
    GCN_FIELD_MARK_KIND_COUNT
} GcnFieldMarkKind;
typedef struct GcnFieldMark {
    uint64_t guest_cycles, time_ns, value;
} GcnFieldMark;
typedef struct GcnFieldMarks {
    uint64_t count;
    GcnFieldMark latest[GCN_FIELD_MARK_CAPACITY];
} GcnFieldMarks;
typedef struct GcnFieldTimeline {
    uint64_t field_cycles, field_time_ns;
    uint64_t field_xfb_generation;
    uint32_t field_xfb_address;
    /* Populated at actual active-video observation. The retrace window above
     * and its physical display_copies/IRQ observations retain their meaning. */
    uint64_t scanout_cycles, scanout_time_ns, scanout_xfb_generation, scanout_token;
    uint64_t scanout_display_copies;
    uint32_t scanout_xfb_address;
    GcnFieldMarks marks[GCN_FIELD_MARK_KIND_COUNT];
} GcnFieldTimeline;

typedef struct GcnFrameCost {
    uint64_t field, time_ns, xfb_generation, disc_io_ns, phase_ns[GCN_FRAME_PHASE_COUNT];
    GcnFrameWork work;
    GcnFieldTimeline timeline;
} GcnFrameCost;

enum { GCN_FRAME_COST_CAPACITY = 4096 };
typedef struct GcnFrameCostRing {
    GcnFrameCost samples[GCN_FRAME_COST_CAPACITY];
    GcnFrameWork work_cursor;
    GcnFieldTimeline timeline;
    uint64_t scanout_copy_cursor;
    uint64_t last_field, ticks[GCN_FRAME_PHASE_COUNT], cursor, ticks_per_second;
    GcnFramePhase phase;
} GcnFrameCostRing;
#endif
