/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef GCNLLR_RECOMPCORE_GRAPHICS_H
#define GCNLLR_RECOMPCORE_GRAPHICS_H
#include <stddef.h>
#include "core/cpu.h"
#include "cp/cp.h"
#include "pe/pe.h"
#include "gcnllr/native_gx.h"
#include "gcnllr/memory_watch.h"
#include "gcnllr/memory_access.h"
#include "gcnllr/gx_fifo_owner.h"
#include "gcnllr/resident_memory.h"
#include "gcnllr/recompcore_frame_cost.h"
#ifdef __cplusplus
extern "C" {
#endif
/* Positions are relative to bytes consumed since the first queued change.
 * A FIFO wrap must not reorder a later view ahead of earlier draws. */
enum { GCN_UI_FIFO_CAPACITY = 512 };
typedef struct GcnUiFifoChange {
    u64 position;
    float scale,anchor;
} GcnUiFifoChange;
typedef struct GcnUiFifo {
    u64 consumed;
    u32 first,count;
    GcnUiFifoChange changes[GCN_UI_FIFO_CAPACITY];
} GcnUiFifo;
typedef struct GcnNativeGraphics {
    CPUState* cpu;
    u32* pi;
    GcnCp cp;
    GcnPe pe;
    const GcnllrNativeGxApi* renderer;
    GcnFrameCostRing* frame_cost;
    const u64* guest_cycles;
    GcnMemoryWatch* memory_watch;
    GcnMemoryGuards* memory_guards;
    GcnResidentMemory* resident;
    u64 resource_arms,resource_traps,prepares[2],resource_prepares[2],fifo_prepares[2],renderer_prepares;
    u8* resident_pages; /* Same owner-only flags bound by native CPU. */
    const GcnResidentPageBounds* resident_bounds;
    GcnResidentPageBounds resource_bounds[GCN_NATIVE_MEMORY_PAGE_COUNT];
    u64 resident_bound_skips;
    bool materializing;
    u64 materializing_token;
    u64 guard_reads,guard_writes,guard_neighbors;
    void (*written)(void* user,u32 address,u32 size);
    void* written_user;
    u8 gather[32], batch[16384];
    u32 gather_size,batch_size;
    GcnUiFifo ui_fifo;
    int (*ui_transform)(float,float,float,float);
    GcnGxFifoOwner direct_fifo;
    bool direct_gather,publication_pending;
    u64 efb_peeks,efb_peek_downloads,efb_peek_download_bytes;
    u64 deferred_batches,deferred_points,deferred_results,deferred_late;
    u64 gather_reject[10];
    u64 direct_bytes,direct_observed_blocks,direct_reclaimed_blocks,direct_rebinds;
    u64 direct_breakpoints,cp_breakpoint_arms,cp_control_stops;
    u64 linked_bursts,chained_bursts;
    u64 elapsed,bytes,bursts,copies,xfb_generation,presented_generation,finish_signals;
    u32 presented_address,presented_width,presented_height,presented_stride;
    u64 presented_token;
    u8* scanout_bytes;
    size_t scanout_capacity;
    bool scanout_valid;
    u64 drain_calls[9],drain_ns[9],profile_report_ns;
    bool profile;
    bool failed;
} GcnNativeGraphics;
static inline bool gcn_native_graphics_fifo_ready(const GcnNativeGraphics* graphics) {
    return graphics->batch_size || graphics->direct_fifo.ready_size;
}
static inline bool gcn_native_graphics_service_needed(const GcnNativeGraphics* graphics) {
    return gcn_native_graphics_fifo_ready(graphics) || graphics->publication_pending;
}
void gcn_native_graphics_init(GcnNativeGraphics*,CPUState*,u32* pi);
bool gcn_native_graphics_start(GcnNativeGraphics*,const GcnllrNativeGxApi*,const char* data,const char* cache,bool hidden);
/* Install only when all CPU/DMA/debug consumers use the memory contract.
 * The page bytes belong to the native CPU module and outlive graphics stop. */
#if GCNLLR_GPU_RESOURCE_EPOCHS
int gcn_native_graphics_resource_epoch(void*,uint32_t,uint32_t,uint64_t*);
#endif
bool gcn_native_graphics_residency(GcnNativeGraphics*,u8* pages,u32 count);
/* Optional eager CPU view. Call before GX starts, after selecting residency.
 * All other clients observe offsets through prepare_memory before access. */
bool gcn_native_graphics_protect_aliases(GcnNativeGraphics*,u8* const* guest_views,u32 guest_view_count);
bool gcn_native_graphics_prepare_memory(GcnNativeGraphics*,u32 offset,u32 size,bool writing);
bool gcn_native_graphics_read(GcnNativeGraphics*,u32 address,u8 size,u64* value);
bool gcn_native_graphics_write(GcnNativeGraphics*,u32 address,u8 size,u64 value);
#if GCNLLR_GX_ONE_COPY
bool gcn_native_graphics_finish_word(GcnNativeGraphics*,u32,u32);
#endif
bool gcn_native_graphics_gather_bytes(GcnNativeGraphics*,const u8*,u32 size);
bool gcn_native_graphics_flush_gather(GcnNativeGraphics*);
bool gcn_native_graphics_ui_view(GcnNativeGraphics*,float scale,float anchor);
bool gcn_native_graphics_advance(GcnNativeGraphics*,u64 cycles);
bool gcn_native_graphics_submit_points(GcnNativeGraphics*);
bool gcn_native_graphics_drain(GcnNativeGraphics*);
/* Retrace-boundary GX service: submit consumed FIFO bytes and publish completed
 * copies and PE finish/token interrupts (or drain the blocking renderer). It
 * neither samples nor presents the framebuffer; present() repeats it first. */
bool gcn_native_graphics_service_display(GcnNativeGraphics*);
bool gcn_native_graphics_present(GcnNativeGraphics*,u32 address,u32 width,u32 height,u32 stride);
void gcn_native_graphics_stop(GcnNativeGraphics*);
#ifdef __cplusplus
}
#endif
#endif
