/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_FIRMWARE_MODULE_H
#define GCNLLR_FIRMWARE_MODULE_H
#include "core/cpu.h"
#ifdef __cplusplus
extern "C" {
#endif
#define GCN_FIRMWARE_MODULE_ABI 2u
typedef bool (*GcnFirmwareModuleCaller)(CPUState*,u32);
typedef bool (*GcnFirmwareModuleBoundary)(void*,CPUState*,u32);
typedef struct {u32 first,size;} GcnFirmwareModuleRange;
typedef struct {
    u32 abi,size,cpu_abi,cpu_size;
    const char* ipl_sha256;
    u32 physical_mem1_bytes;
    u32 range_count;
    const GcnFirmwareModuleRange* ranges;
    bool (*dispatch)(CPUState*);
    void (*bind_context)(GcnFirmwareModuleCaller,GcnFirmwareModuleBoundary,void*);
    u64 (*calls)(void);
    u64 (*turns)(void);
} GcnFirmwareModuleApi;
typedef const GcnFirmwareModuleApi* (*GcnGetFirmwareModuleApi)(void);
#ifdef __cplusplus
}
#endif
#endif
