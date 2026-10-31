/* SPDX-License-Identifier: MIT -- build-selected exact-byte ownership capability. */
#ifndef GCNLLR_MEMORY_BYTES_H
#define GCNLLR_MEMORY_BYTES_H
#include "gcnllr/memory_access.h"
#include "gcnllr/resident_memory.h"
#ifdef __cplusplus
extern "C" {
#endif
#define GCN_NATIVE_MEMORY_MODE_BYTES 3u
typedef struct {
    uint32_t abi,size;
    uint8_t* pages;
    uint8_t* bytes;
    uint32_t byte_count,page_count;
} GcnNativeMemoryByteMaps;
typedef const GcnNativeMemoryByteMaps* (*GcnGetMemoryByteMaps)(GcnNativeMemoryPrepare,void*);
#if defined(GCNLLR_MEMORY_FIXED) && GCNLLR_MEMORY_FIXED && GCNLLR_MEMORY_BYTES
#if defined(_WIN32)
__declspec(dllexport)
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((visibility("default")))
#endif
const GcnNativeMemoryByteMaps* gcnllr_module_memory_bytes_v1(GcnNativeMemoryPrepare,void*);
#endif
/* Owner-thread-only, bind once to an empty manager. Dedicated exact byte
 * flags must not overlap page flags; capacity covers physical MEM1. Both
 * arrays outlive successful destroy. Nonzero is pending, including transient
 * references during publication; no off-owner query permission is implied. */
bool gcn_resident_memory_set_byte_flags(GcnResidentMemory*,uint8_t*,uint32_t);
#ifdef __cplusplus
}
#endif
#endif
