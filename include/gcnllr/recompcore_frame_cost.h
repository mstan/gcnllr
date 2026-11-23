/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_RECOMPCORE_FRAME_COST_H
#define GCNLLR_RECOMPCORE_FRAME_COST_H
#include <stdint.h>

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

typedef struct GcnFrameCost {
    uint64_t field, time_ns, xfb_generation, disc_io_ns, phase_ns[GCN_FRAME_PHASE_COUNT];
    GcnFrameWork work;
} GcnFrameCost;

enum { GCN_FRAME_COST_CAPACITY = 4096 };
typedef struct GcnFrameCostRing {
    GcnFrameCost samples[GCN_FRAME_COST_CAPACITY];
    GcnFrameWork work_cursor;
    uint64_t last_field, ticks[GCN_FRAME_PHASE_COUNT], cursor, ticks_per_second;
    GcnFramePhase phase;
} GcnFrameCostRing;
#endif
