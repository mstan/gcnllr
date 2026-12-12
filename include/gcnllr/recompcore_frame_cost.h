/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_RECOMPCORE_FRAME_COST_H
#define GCNLLR_RECOMPCORE_FRAME_COST_H
#include <stdint.h>
#define GCN_FRAME_TIMELINE_VERSION 3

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

/* Copy counters, by observation point (see docs/CONTRACTS.md, "Frame costs"):
 * - work.display_copies: physical display copies completed between two retrace
 *   boundaries. A copy that lands just after a boundary makes 0 then 2; that
 *   phase drift alone is NOT a dropped frame.
 * - timeline.scanout_display_copies: copies completed between two active-video
 *   scanouts.
 * - timeline.dropped_display_copies: copies the guest completed into a scanned
 *   framebuffer and then overwrote entirely before any scanout showed them.
 *   Only this counter (and the "dropped_frame" hitch event) records a lost frame. */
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
    /* Detected during this retrace interval; see GcnDisplayCopyTracker. */
    uint64_t dropped_display_copies;
} GcnFieldTimeline;

/* Guest display-copy fate, independent of host presentation. A completed
 * display copy stays pending until an active-video scanout covers its
 * destination (shown) or newer display copies overwrite all of it first. The
 * latter is a dropped frame only when the destination lies in a framebuffer the
 * VI has scanned out; scratch XFB-format copies are never classified. Showing
 * one image for several fields (a 30 fps title) or one field late records
 * nothing, and neither does a frame assembled from strips whose rows overlap.
 * A scanout that repeats an image while a newer copy waits elsewhere is not
 * recorded: a title may flip on its own schedule, so it is not unambiguous. */
enum { GCN_PENDING_DISPLAY_COPIES = 8, GCN_SCANNED_FRAMEBUFFERS = 4 };
typedef struct GcnDisplayRange {
    uint32_t address, bytes;
} GcnDisplayRange;
typedef struct GcnPendingDisplayCopy {
    uint64_t sequence, time_ns;
    GcnDisplayRange range;
} GcnPendingDisplayCopy;
typedef struct GcnDisplayCopyTracker {
    uint64_t completed, dropped;
    uint32_t pending_count, framebuffer_count;
    GcnPendingDisplayCopy pending[GCN_PENDING_DISPLAY_COPIES];
    GcnDisplayRange framebuffers[GCN_SCANNED_FRAMEBUFFERS];
    /* Nonzero while rollback re-simulates already observed fields. */
    uint32_t replaying;
} GcnDisplayCopyTracker;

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
    GcnDisplayCopyTracker display;
} GcnFrameCostRing;
#endif
