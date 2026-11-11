/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_NATIVE_MODULE_H
#define GCNLLR_NATIVE_MODULE_H
#include "core/cpu.h"
#include "gcnllr/memory_access.h"
#include "gcnllr/firmware_module.h"
#include "gcnllr/firmware_services.h"
#include "gcnllr/native_render_boundary.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct GcnNativeModule GcnNativeModule;
typedef bool (*GcnNativeModuleBoundary)(void*,CPUState*,u32 address);
typedef struct GcnNativeModuleStats {
    u64 calls,verifications,rejections,boundary_skips;
    bool direct,gather_words,gather_bytes;
    u32 sdk_providers;
    u64 sdk_queries,sdk_ready;
    bool inline_boundary;
} GcnNativeModuleStats;
typedef struct GcnNativeModuleFastConfig {
    const bool* failed;
    const bool* decrementer_pending;
    const u32* pi_cause;
    const u32* pi_mask;
    void (*gather_word)(u64,u8);
    void (*gather_bytes)(const u8*,u32);
    bool sdk_hle;
    /* Caller promises its boundary has only the supplied terminal/IRQ flags
     * and CPU exception state. Address-specific observers must leave false. */
    bool inline_boundary;
    bool title_math;
} GcnNativeModuleFastConfig;
/* Select and initialize the donor's fixed CPU/MEM1 storage BEFORE reset.
 * Loads native code only. Never installs guest DOL/REL bytes or boot globals. */
GcnNativeModule* gcn_native_module_open(const char* absolute_path,const char game_id[6]);
/* No mounted title is required for a firmware-bearing module. Its exact IPL,
 * CPU ABI and physical memory contract must match before reset. */
GcnNativeModule* gcn_native_module_open_bios(const char*,const char* ipl_sha256);
bool gcn_native_module_firmware_bind(GcnNativeModule*,const char* ipl_sha256,GcnFirmwareModuleCaller,GcnFirmwareModuleBoundary,void*);
/* 0 = original static body handles this address, 1 = native work retired,
 * -1 = terminal selected-provider failure. Never interprets instructions. */
int gcn_native_module_firmware_call(GcnNativeModule*);
u64 gcn_native_module_firmware_calls(const GcnNativeModule*);
u64 gcn_native_module_firmware_turns(const GcnNativeModule*);
const GcnFirmwareServicesApi* gcn_native_module_services(GcnNativeModule*);
CPUState* gcn_native_module_cpu(GcnNativeModule*);
/* Returns module-owned page bytes after installing its separate callback.
 * NULL means this compiled module cannot participate in deferred memory. */
u8* gcn_native_module_memory(GcnNativeModule*,GcnNativeMemoryPrepare,void*);
void gcn_native_module_state_loaded(GcnNativeModule*);
void gcn_native_module_set_boundary(GcnNativeModule*,GcnNativeModuleBoundary,void* user);
/* Bind once to the actual machine's flags/writers. NULL drains and detaches.
 * Direct calls still verify code and query the machine before skipping an edge. */
void gcn_native_module_set_fast_paths(GcnNativeModule*,const GcnNativeModuleFastConfig*);
/* Optional build-selected title renderer. Modules without this extension keep
 * their existing CPU/graphics path. Rebinding resets its native resource cache. */
void gcn_native_module_set_render_boundary(GcnNativeModule*,GcnNativeRenderBoundary,void*);
bool gcn_native_module_call(GcnNativeModule*);
/* Revoke observed REL metadata permission and make the target writable before
 * kernel I/O/DMA. Unlike native stores, kernel writes cannot take our VEH. */
bool gcn_native_module_prepare_write(GcnNativeModule*,u32 address,u32 size);
void gcn_native_module_invalidate(GcnNativeModule*,u32 address,u32 size);
GcnNativeModuleStats gcn_native_module_stats(const GcnNativeModule*);
void gcn_native_module_close(GcnNativeModule*);
#ifdef __cplusplus
}
#endif
#endif
