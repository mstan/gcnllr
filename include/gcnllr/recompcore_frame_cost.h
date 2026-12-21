/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_RECOMPCORE_FRAME_COST_H
#define GCNLLR_RECOMPCORE_FRAME_COST_H
#include <stdint.h>
#include "gcnllr/hitch_ring.h"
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
    /* Sub-phases. Each folds into one top-level bucket (gcn_frame_parent)
     * so the eleven published buckets keep their meaning and still sum to
     * wall; the split is published beside them. */
    GCN_FRAME_LINK,              /* SI/JoyBus transaction service (DEVICE) */
    GCN_FRAME_LINK_ADVANCE,      /* handheld catch-up inside a transaction (DEVICE) */
    GCN_FRAME_FIELD_SERVICE,     /* retrace GX service, host status, pads (PRESENT) */
    GCN_FRAME_HANDHELD_ADVANCE,  /* per-field handheld catch-up (PRESENT) */
    GCN_FRAME_HANDHELD_DRAW,     /* simulation time submitting handheld frames (PRESENT) */
    GCN_FRAME_HANDHELD_AUDIO,    /* handheld audio drain/mix/queue (PRESENT) */
    GCN_FRAME_PHASE_COUNT
} GcnFramePhase;
enum { GCN_FRAME_TOP_PHASE_COUNT = GCN_FRAME_LINK };
static inline GcnFramePhase gcn_frame_parent(GcnFramePhase phase) {
    switch(phase) {
    case GCN_FRAME_LINK: case GCN_FRAME_LINK_ADVANCE: return GCN_FRAME_DEVICE;
    case GCN_FRAME_FIELD_SERVICE: case GCN_FRAME_HANDHELD_ADVANCE:
    case GCN_FRAME_HANDHELD_DRAW: case GCN_FRAME_HANDHELD_AUDIO: return GCN_FRAME_PRESENT;
    default: return phase;
    }
}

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
/* Outcomes of the native frame-slot wait. Bails return to the original SDK
 * yield; completions end the wait without it. */
typedef enum GcnFrameWaitOutcome {
    GCN_FRAME_WAIT_BAIL_INTERRUPT,     /* inside a native interrupt handler */
    GCN_FRAME_WAIT_BAIL_EE_OFF,        /* MSR.EE clear on entry */
    GCN_FRAME_WAIT_BAIL_NOT_THREAD,    /* no current thread, or context != thread */
    GCN_FRAME_WAIT_BAIL_READY_QUEUE,   /* run queue nonzero on entry */
    GCN_FRAME_WAIT_LOOP_EE_OFF,        /* MSR.EE cleared while waiting */
    GCN_FRAME_WAIT_LOOP_READY_QUEUE,   /* a thread became ready while waiting */
    GCN_FRAME_WAIT_DONE_RESUME,        /* a delivered interrupt switched/resumed */
    GCN_FRAME_WAIT_DONE_SLOTS,         /* pending slots drained or abort flag set */
    GCN_FRAME_WAIT_DONE_DEADLINE,      /* SDK abort deadline elapsed */
    GCN_FRAME_WAIT_BAIL_GUARD,
    GCN_FRAME_WAIT_HIGHER, GCN_FRAME_WAIT_FOREIGN, GCN_FRAME_WAIT_PARK,
    GCN_FRAME_WAIT_PIN, GCN_FRAME_WAIT_PENDING, GCN_FRAME_WAIT_SOLO, GCN_FRAME_WAIT_GROUP,
    GCN_FRAME_WAIT_PREDICATE,
    GCN_FRAME_WAIT_LAST_PREDICATE=GCN_FRAME_WAIT_PREDICATE+7,
    GCN_FRAME_WAIT_OUTCOME_COUNT
} GcnFrameWaitOutcome;

/* Stage counters: cumulative uint64 values whose per-field deltas are
 * published (X(name) order is the publication order). Ports are handheld
 * Joy Bus ports 0-3. Every title publishes them; absent producers read 0. */
#define GCN_FRAME_PORT_COUNTERS(X,p) \
    X(link_transfers_##p) X(link_failures_##p) X(link_norep_latches_##p) \
    X(link_norep_reads_##p) X(link_norep_clears_##p) \
    X(gba_run_until_##p) X(gba_slices_##p) X(gba_passes_##p) X(gba_cycles_##p) \
    X(gba_frames_##p) X(gba_native_frames_##p) X(gba_presents_##p)
#define GCN_FRAME_STAGE_COUNTERS(X) \
    GCN_FRAME_PORT_COUNTERS(X,0) GCN_FRAME_PORT_COUNTERS(X,1) \
    GCN_FRAME_PORT_COUNTERS(X,2) GCN_FRAME_PORT_COUNTERS(X,3) \
    X(gba_yield_returned) X(gba_yield_deadline) X(gba_yield_unsafe) X(gba_yield_instruction) \
    X(gba_yield_irq_entry) X(gba_yield_irq_return) X(gba_yield_halt) \
    X(gba_halted_skips) X(gba_halt_wakes) \
    X(gba_presenter_ns) X(gba_gl_frames) X(gba_gl_vram_bytes) X(gba_gl_plane_bytes) X(gba_gl_draws) \
    X(gba_instruction_ticks) X(gba_block_boundaries) X(gba_bus_calls) X(gba_device_runs) X(gba_scanlines) \
    X(efb_peeks) X(efb_peek_downloads) X(efb_peek_download_bytes) X(deferred_batches) \
    X(deferred_points) X(deferred_results) X(deferred_late) X(scalar_quant_device) \
    X(scalar_device_0) X(scalar_device_1) X(scalar_device_2) X(scalar_device_3) \
    X(scalar_device_4) X(scalar_device_5) X(scalar_device_6) X(scalar_device_7) \
    X(scalar_device_8) X(scalar_device_9) X(scalar_device_a) X(scalar_device_b) \
    X(scalar_device_c) X(scalar_device_d) X(scalar_device_e) X(scalar_device_f) \
    X(gather_reject_pages) X(gather_reject_link) X(gather_reject_read) X(gather_reject_breakpoint) \
    X(gather_reject_pending) X(gather_reject_align) X(gather_reject_bounds) X(gather_reject_pointer) \
    X(gather_reject_base) X(gather_reject_end) \
    X(phase_switches) X(device_credits) X(device_services) X(resource_arms) X(resource_traps) \
    X(prepare_read) X(prepare_write) X(prepare_resource_read) X(prepare_resource_write) \
    X(native_misses) X(interpreted_instructions) X(fallback_ns) \
    X(audio_missing_bytes) X(audio_producer_frames) X(gather_stores) X(gather_bytes) X(gather_inline) X(scalar_device) X(scalar_flagged) \
    X(scalar_cross) X(scalar_reservation) X(scalar_journal) X(prepare_fifo_read) X(prepare_fifo_write) \
    X(prepare_cpu_read) X(prepare_cpu_write) X(prepare_gx_read) \
    X(resource_compares) X(resource_compare_bytes) X(resource_skipped_bytes) X(resource_verified) X(resource_refreshes) \
    X(ppc_work_cycles) X(ppc_services) X(ppc_generated_services) \
    X(ppc_thread_saves) X(ppc_frame_waits) X(ppc_frame_wait_cycles) \
    X(ppc_wait_higher) X(ppc_wait_foreign) X(ppc_wait_park) X(ppc_wait_pin) X(ppc_wait_pending) \
    X(ppc_wait_solo) X(ppc_wait_group) X(ppc_wait_predicate0) X(ppc_wait_predicate1) \
    X(ppc_wait_predicate2) X(ppc_wait_predicate3) X(ppc_wait_predicate4) X(ppc_wait_predicate5) \
    X(ppc_wait_predicate6) X(ppc_wait_predicate7) \
    X(ppc_wait_interrupt) X(ppc_wait_ee_off) X(ppc_wait_not_thread) X(ppc_wait_ready_queue) \
    X(ppc_wait_loop_ee_off) X(ppc_wait_loop_ready_queue) X(ppc_wait_resume) X(ppc_wait_slots) X(ppc_wait_deadline) X(ppc_wait_guard) \
    X(gx_reinterpret_count) X(gx_reinterpret_ns) X(render_cpu_ns) X(fifo_cpu_ns) X(compile_cpu_ns) \
    X(cache_writer_cpu_ns) X(blob_writer_cpu_ns) X(session_writer_cpu_ns) X(audio_cpu_ns) \
    X(ppc_skipped_cycles) X(ppc_idle_spins) X(ppc_idle_cycles) X(ppc_idle_ns) \
    X(gx_palette_hits) X(gx_palette_conversions) X(gx_palette_convert_ns) X(gx_palette_create_ns) \
    X(gx_palette_uncached) X(gx_palette_miss_no_identity) X(gx_palette_miss_new_object) \
    X(gx_palette_miss_no_handle) X(gx_palette_miss_texture_data) X(gx_palette_miss_tlut_object) \
    X(gx_palette_miss_tlut_data) \
    X(gx_static_hits) X(gx_static_creates) X(gx_static_create_ns) X(gx_static_uncached) \
    X(gx_static_miss_no_identity) X(gx_static_miss_new_object) X(gx_static_miss_no_handle) \
    X(gx_static_miss_texture_data) X(gx_static_miss_tlut_attached) \
    X(gx_dynamic_palette_conversions) X(gx_texture_upload_bytes) \
    X(gx_eager_texture_copies) X(gx_owned_texture_copies) X(gx_copy_resolve_ns) X(gx_copy_segment_ns) \
    X(gx_copy_wait_ns) X(gx_copy_encode_ns) X(gx_copy_write_ns) X(gx_owned_copy_capture_ns) \
    X(gx_resident_texture_hits) X(gx_resident_texture_materializations) X(gx_resident_texture_incompatible)
typedef struct GcnFrameStageCounters {
#define GCN_FRAME_COUNTER_FIELD(name) uint64_t name;
    GCN_FRAME_STAGE_COUNTERS(GCN_FRAME_COUNTER_FIELD)
#undef GCN_FRAME_COUNTER_FIELD
    /* Per hitch cause: summed span time and span count, every span, all
     * threads (gcn_hitch_span_totals). Nested spans overlap. */
    uint64_t span_ns[GCN_HITCH_CAUSE_COUNT], spans[GCN_HITCH_CAUSE_COUNT];
} GcnFrameStageCounters;

typedef struct GcnFrameWork {
    uint64_t fifo_bytes, draws, display_copies, texture_copies;
    uint64_t resident_materializations, gx_readback_ns, disc_io_ticks, audio_submit_ns;
    uint64_t native_resume[GCN_RESUME_EVENT_COUNT];
    uint64_t sampled_resumes, resume_sample_ns;
    GcnFrameStageCounters stage;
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
    uint64_t phase_cycles[GCN_FRAME_PHASE_COUNT],main_cycles[GCN_FRAME_PHASE_COUNT],thread_cycles;
    uint32_t processor,context_switches;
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
    uint64_t main_cycles[GCN_FRAME_PHASE_COUNT], main_cursor;
    uint64_t phase_cycles[GCN_FRAME_PHASE_COUNT], cycle_cursor, thread_cursor, phase_switches;
    uint32_t switch_cursor;
    GcnFramePhase phase;
    GcnDisplayCopyTracker display;
} GcnFrameCostRing;
#endif
