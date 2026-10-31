/* SPDX-License-Identifier: MIT -- build-selected exact CPU owner. */
#include "gcnllr/memory_bytes.h"
#include <stddef.h>
#if GCNLLR_MEMORY_BYTES
uint8_t gcnllr_memory_pages[GCN_NATIVE_MEMORY_PAGE_COUNT];
uint8_t gcnllr_memory_bytes[GCN_NATIVE_MEMORY_BYTES];
static GcnNativeMemoryPrepare prepare_callback;
static void* prepare_user;
static const GcnNativeMemoryByteMaps maps={1u,sizeof(GcnNativeMemoryByteMaps),
    gcnllr_memory_pages,gcnllr_memory_bytes,GCN_NATIVE_MEMORY_BYTES,GCN_NATIVE_MEMORY_PAGE_COUNT};
/* Fail closed with the original deferred-copy host, which cannot publish the
 * exact array. It must not silently see an always-clear ownership index. */
uint8_t* gcnllr_module_memory_v1(GcnNativeMemoryPrepare prepare,void* user) {
    (void)prepare;(void)user;return NULL;
}
uint32_t gcnllr_module_memory_mode_v1(void) {return GCN_NATIVE_MEMORY_MODE_BYTES;}
const GcnNativeMemoryByteMaps* gcnllr_module_memory_bytes_v1(GcnNativeMemoryPrepare prepare,void* user) {
    prepare_callback=prepare;prepare_user=user;return &maps;
}
bool gcn_native_memory_prepare_offset(uint32_t offset,uint32_t size,bool writing) {
    if(offset>GCN_NATIVE_MEMORY_BYTES || size>GCN_NATIVE_MEMORY_BYTES-offset)return false;
    if(!gcn_native_memory_pending_range(offset,size))return true;
    return prepare_callback && prepare_callback(prepare_user,offset,size,writing);
}
#else
/* SPDX-License-Identifier: MIT */
#include "gcnllr/memory_access.h"
#include <stddef.h>
#if GCNLLR_MEMORY_EAGER
uint8_t* gcnllr_module_memory_v1(GcnNativeMemoryPrepare prepare,void* user) {
    (void)prepare;(void)user;return NULL;
}
uint32_t gcnllr_module_memory_mode_v1(void) {return GCN_NATIVE_MEMORY_MODE_EAGER;}
bool gcn_native_memory_prepare_offset(uint32_t offset,uint32_t size,bool writing) {
    (void)writing;
    return offset<=GCN_NATIVE_MEMORY_BYTES && size<=GCN_NATIVE_MEMORY_BYTES-offset;
}
#else
static GcnNativeMemoryPrepare prepare_callback;
static void* prepare_user;
#if defined(GCNLLR_MEMORY_FIXED) && GCNLLR_MEMORY_FIXED
uint8_t gcnllr_memory_pages[GCN_NATIVE_MEMORY_PAGE_COUNT];
uint8_t* gcnllr_module_memory_v1(GcnNativeMemoryPrepare prepare,void* user) {
    prepare_callback=prepare;prepare_user=user;return gcnllr_memory_pages;
}
#else
const uint8_t* gcnllr_memory_pages;
void gcn_native_memory_bind(const uint8_t* pages,GcnNativeMemoryPrepare prepare,void* user) {
    gcnllr_memory_pages=pages;prepare_callback=prepare;prepare_user=user;
}
#endif
bool gcn_native_memory_prepare_offset(uint32_t offset,uint32_t size,bool writing) {
    if(offset>GCN_NATIVE_MEMORY_BYTES || size>GCN_NATIVE_MEMORY_BYTES-offset)return false;
    if(!gcn_native_memory_pending_range(offset,size))return true;
    return prepare_callback && prepare_callback(prepare_user,offset,size,writing);
}

#if defined(GCNLLR_MEMORY_FIXED) && GCNLLR_MEMORY_FIXED
uint32_t gcnllr_module_memory_mode_v1(void) {return GCN_NATIVE_MEMORY_MODE_GUARDED;}
#endif
#endif

#endif
