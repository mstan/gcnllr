/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef GCNLLR_RECOMPCORE_GRAPHICS_H
#define GCNLLR_RECOMPCORE_GRAPHICS_H
#include <stddef.h>
#include "core/cpu.h"
#include "cp/cp.h"
#include "pe/pe.h"
#include "gcnllr/native_gx.h"
#include "gcnllr/memory_watch.h"
#include "gcnllr/resident_memory.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct GcnNativeGraphics {
    CPUState* cpu;
    u32* pi;
    GcnCp cp;
    GcnPe pe;
    const GcnllrNativeGxApi* renderer;
    GcnMemoryWatch* memory_watch;
    GcnResidentMemory* resident;
    const u8* resident_pages; /* Same owner-only flags bound by native CPU. */
    bool materializing;
    u64 materializing_token;
    void (*written)(void* user,u32 address,u32 size);
    void* written_user;
    u8 gather[32], batch[16384];
    u32 gather_size,batch_size;
    u64 elapsed,bytes,bursts,copies,xfb_generation,presented_generation,finish_signals;
    u32 presented_address,presented_width,presented_height,presented_stride;
    u64 presented_token;
    u8* scanout_bytes;
    size_t scanout_capacity;
    bool scanout_valid;
    u64 drain_calls[9],drain_ns[9],profile_report_ns;
    bool profile;
    bool failed;
    u64 native_boundaries,native_boundary_padding;
} GcnNativeGraphics;
void gcn_native_graphics_init(GcnNativeGraphics*,CPUState*,u32* pi);
bool gcn_native_graphics_start(GcnNativeGraphics*,const GcnllrNativeGxApi*,const char* data,const char* cache,bool hidden);
/* Install only when all CPU/DMA/debug consumers use the memory contract.
 * The page bytes belong to the native CPU module and outlive graphics stop. */
bool gcn_native_graphics_residency(GcnNativeGraphics*,u8* pages,u32 count);
bool gcn_native_graphics_prepare_memory(GcnNativeGraphics*,u32 offset,u32 size,bool writing);
bool gcn_native_graphics_read(GcnNativeGraphics*,u32 address,u8 size,u64* value);
bool gcn_native_graphics_write(GcnNativeGraphics*,u32 address,u8 size,u64 value);
bool gcn_native_graphics_gather_bytes(GcnNativeGraphics*,const u8*,u32 size);
bool gcn_native_graphics_advance(GcnNativeGraphics*,u64 cycles);
bool gcn_native_graphics_drain(GcnNativeGraphics*);
/* Transitional mixed-renderer handoff: complete only earlier legacy ingress,
 * keeping real 32-byte ring/CP effects, before a command-free typed draw. */
bool gcn_native_graphics_native_boundary(GcnNativeGraphics*);
bool gcn_native_graphics_present(GcnNativeGraphics*,u32 address,u32 width,u32 height,u32 stride);
void gcn_native_graphics_stop(GcnNativeGraphics*);
#ifdef __cplusplus
}
#endif
#endif
