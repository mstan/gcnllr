/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_MEMORY_ACCESS_H
#define GCNLLR_MEMORY_ACCESS_H
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#ifndef GCNLLR_MEMORY_BYTES
#define GCNLLR_MEMORY_BYTES 0
#endif
#if GCNLLR_MEMORY_BYTES != 0 && GCNLLR_MEMORY_BYTES != 1
#error GCNLLR_MEMORY_BYTES must be 0 or 1
#endif
#if GCNLLR_MEMORY_BYTES && GCNLLR_MEMORY_EAGER
#error Exact-byte and eager CPU policies are different build choices
#endif
#if GCNLLR_MEMORY_BYTES && !(defined(GCNLLR_MEMORY_FIXED) && GCNLLR_MEMORY_FIXED)
#error Exact-byte CPU observation requires the fixed CPU module
#endif
#ifdef __cplusplus
extern "C" {
#endif
#define GCN_NATIVE_MEMORY_BYTES 0x02000000u
#define GCN_NATIVE_MEMORY_PAGE_SHIFT 12u
#define GCN_NATIVE_MEMORY_PAGE_COUNT (GCN_NATIVE_MEMORY_BYTES >> GCN_NATIVE_MEMORY_PAGE_SHIFT)

/* Build-selected CPU module policy. Hosts retain the guarded observer API.
 * Eager modules require every GPU copy to be real MEM1 bytes before any CPU,
 * DMA or debugger observation; they cannot accept resident ownership. */
#ifndef GCNLLR_MEMORY_EAGER
#define GCNLLR_MEMORY_EAGER 0
#endif
#if GCNLLR_MEMORY_EAGER != 0 && GCNLLR_MEMORY_EAGER != 1
#error GCNLLR_MEMORY_EAGER must be 0 or 1
#endif
#if GCNLLR_MEMORY_EAGER && !(defined(GCNLLR_MEMORY_FIXED) && GCNLLR_MEMORY_FIXED)
#error Guard-free eager memory is a fixed CPU module build policy, not a host observer mode
#endif
#define GCN_NATIVE_MEMORY_MODE_GUARDED 1u
#define GCN_NATIVE_MEMORY_MODE_EAGER 2u

typedef bool (*GcnNativeMemoryPrepare)(void* user,uint32_t offset,uint32_t size,bool writing);
#if defined(GCNLLR_MEMORY_FIXED) && GCNLLR_MEMORY_FIXED
#if !GCNLLR_MEMORY_EAGER
#if !defined(_WIN32) && (defined(__GNUC__) || defined(__clang__))
__attribute__((visibility("hidden")))
#endif
extern uint8_t gcnllr_memory_pages[GCN_NATIVE_MEMORY_PAGE_COUNT];
#endif
/* Guarded modules own this array; eager modules have none and return NULL.
 * Install the guarded callback before publishing pending
 * bytes. The host binds to the returned array; it does not keep another map. */
#if defined(_WIN32)
__declspec(dllexport)
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((visibility("default")))
#endif
uint8_t* gcnllr_module_memory_v1(GcnNativeMemoryPrepare,void* user);
/* Immutable compiled identity; eager memory_v1 always returns NULL. */
#if defined(_WIN32)
__declspec(dllexport)
#elif defined(__GNUC__) || defined(__clang__)
__attribute__((visibility("default")))
#endif
uint32_t gcnllr_module_memory_mode_v1(void);
#else
extern const uint8_t* gcnllr_memory_pages;
void gcn_native_memory_bind(const uint8_t* pages,GcnNativeMemoryPrepare,void* user);
#endif
#if defined(GCNLLR_MEMORY_FIXED) && GCNLLR_MEMORY_FIXED && GCNLLR_MEMORY_BYTES
#if !defined(_WIN32) && (defined(__GNUC__) || defined(__clang__))
__attribute__((visibility("hidden")))
#endif
extern uint8_t gcnllr_memory_bytes[GCN_NATIVE_MEMORY_BYTES];
/* Exact flags are published once by the copy owner. Small native loads use
 * one unaligned flag-word read; memcpy keeps this portable and alias-safe. */
static inline bool gcn_native_memory_pending_bytes(uint32_t offset,uint32_t size) {
    const uint8_t* p=gcnllr_memory_bytes+offset;
    while(size>=8u) {uint64_t bits;memcpy(&bits,p,8u);if(bits)return true;p+=8u;size-=8u;}
    if(size&4u) {uint32_t bits;memcpy(&bits,p,4u);if(bits)return true;p+=4u;}
    if(size&2u) {uint16_t bits;memcpy(&bits,p,2u);if(bits)return true;p+=2u;}
    return (size&1u) && *p!=0;
}
#endif
/* Owner-thread-only state. NULL/unbound flags are the eager path. Never
 * detach/replace a binding or free its array while pending bytes remain or
 * while users can access it. Materialization writes bypass these helpers.
 * A pending range with no callback fails; it must never read stale RAM.
 * A failed callback owns terminal host failure/reporting. Helpers return
 * zero/no-store without reservation or write-journal side effects. */
#if defined(GCNLLR_MEMORY_FIXED) && GCNLLR_MEMORY_FIXED && !defined(_WIN32) && \
    (defined(__GNUC__) || defined(__clang__))
__attribute__((visibility("hidden")))
#endif
bool gcn_native_memory_prepare_offset(uint32_t offset,uint32_t size,bool writing);

static inline bool gcn_native_memory_pending_range(uint32_t offset,uint32_t size) {
    if(offset>GCN_NATIVE_MEMORY_BYTES || size>GCN_NATIVE_MEMORY_BYTES-offset)return true;
    if(!size)return false;
#if GCNLLR_MEMORY_EAGER
    return false;
#elif defined(GCNLLR_MEMORY_FIXED) && GCNLLR_MEMORY_FIXED && GCNLLR_MEMORY_BYTES
    return gcn_native_memory_pending_bytes(offset,size);
#else
#if defined(GCNLLR_MEMORY_FIXED) && GCNLLR_MEMORY_FIXED
    const uint8_t* pages=gcnllr_memory_pages;
#else
    const uint8_t* pages=gcnllr_memory_pages;
    if(!pages)return false;
#endif
    const uint32_t page_size=1u<<GCN_NATIVE_MEMORY_PAGE_SHIFT;
    const uint32_t first=offset>>GCN_NATIVE_MEMORY_PAGE_SHIFT;
    /* A span no longer than one page touches at most two pages. */
    if(size<=page_size) {
        if(pages[first])return true;
        return (offset&(page_size-1u))+size>page_size && pages[first+1u]!=0;
    }
    const uint32_t last=(offset+size-1)>>GCN_NATIVE_MEMORY_PAGE_SHIFT;
    for(uint32_t page=first;page<=last;page++)if(pages[page])return true;
    return false;
#endif
}

/* This fast check uses the distinct fixed MEM1 object, preserving its
 * separation from CPUState for the compiler. It admits only a whole pointer
 * range inside that object. Aliases and pending ranges use the general helper.
 * In an eager module this is an ownership permission only and is constant
 * true for every already-resolved non-null pointer. The sole production caller
 * resolves/validates via get_ram_ptr first; it never validates a pointer here.
 * General prepare_pointer/prepare_offset retain their argument validation. */
static inline bool gcn_native_memory_fixed_clear(const void* fixed,uint32_t capacity,
                                                 const void* pointer,uint32_t size) {
#if GCNLLR_MEMORY_EAGER
    (void)fixed;(void)capacity;(void)pointer;(void)size;return true;
#else
    const uintptr_t base=(uintptr_t)fixed,at=(uintptr_t)pointer;
    if(!fixed || !pointer || at<base || at-base>capacity || size>capacity-(at-base))return false;
    return !gcn_native_memory_pending_range((uint32_t)(at-base),size);
#endif
}

/* A resolved alias may name actual MEM1 under an unrelated guest address.
 * Test pointer membership, not guest address bits. For a pointer spanning
 * MEM1 and other backing, prepare just its physical MEM1 intersection. */
static inline bool gcn_native_memory_prepare_pointer(const void* mem1,uint32_t physical_size,
                                                      const void* pointer,uint32_t size,bool writing) {
    if(!size)return true;
    if(!pointer)return false;
    const uintptr_t base=(uintptr_t)mem1,at=(uintptr_t)pointer;
    if(size>UINTPTR_MAX-at || (mem1 && physical_size>UINTPTR_MAX-base))return false;
    if(!mem1 || !physical_size)return true;
    uint32_t offset,length;
    if(at>=base) {
        const uintptr_t difference=at-base;
        if(difference>=physical_size)return true;
        offset=(uint32_t)difference;
        length=size<physical_size-offset ? size:physical_size-offset;
    } else {
        const uintptr_t prefix=base-at;
        if(prefix>=size)return true;
        offset=0;length=size-(uint32_t)prefix;
        if(length>physical_size)length=physical_size;
    }
    return !gcn_native_memory_pending_range(offset,length) ||
        gcn_native_memory_prepare_offset(offset,length,writing);
}
#ifdef __cplusplus
}
#endif
#endif
