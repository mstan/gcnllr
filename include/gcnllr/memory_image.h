/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_MEMORY_IMAGE_H
#define GCNLLR_MEMORY_IMAGE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct GcnMemoryImage GcnMemoryImage;
/* Single-owner-thread immutable byte images. The caller parks all writers.
 * Every byte is compared, so direct CPU, DMA, GPU, HLE and mod writers need
 * no new write barrier. Equal pages share storage; changed pages are copied.
 * previous is borrowed only during capture. Images outlive their ancestors. */
GcnMemoryImage* gcn_memory_image_capture(const void*,size_t,const GcnMemoryImage* previous);
/* Optional deterministic byte hash. Changed pages are hashed once; shared
 * immutable pages retain their hash. Every byte is still compared at capture.
 * The hash function must remain the same for an image lineage. */
typedef uint64_t (*GcnMemoryPageHash)(const void*,size_t);
GcnMemoryImage* gcn_memory_image_capture_hashed(const void*,size_t,
    const GcnMemoryImage* previous,GcnMemoryPageHash);
/* A complete, parked write tracker may prove pages unchanged since previous.
 * There is one flag per4096-byte page, including a short tail. Dirty pages
 * still compare their actual bytes. No previous image means a full capture. */
GcnMemoryImage* gcn_memory_image_capture_dirty(const void*,size_t,
    const GcnMemoryImage* previous,GcnMemoryPageHash,const uint8_t*,size_t count);
bool gcn_memory_image_fingerprint(const GcnMemoryImage*,uint64_t*);
bool gcn_memory_image_restore(const GcnMemoryImage*,void*,size_t);
/* current describes the parked destination exactly. Only pages with a
 * different immutable owner are copied. All ranges are prepared before any
 * bytes are committed; NULL current requests a complete restore. */
typedef bool (*GcnMemoryImagePrepare)(void*,size_t offset,size_t size);
bool gcn_memory_image_restore_from(const GcnMemoryImage*,const GcnMemoryImage* current,
    void*,size_t,GcnMemoryImagePrepare,void*,size_t* copied);
/* Independent full-byte observation for qualification/debugging. */
bool gcn_memory_image_matches(const GcnMemoryImage*,const void*,size_t);
bool gcn_memory_image_matches_range(const GcnMemoryImage*,const void*,size_t,size_t offset,size_t length);
bool gcn_memory_image_retain(GcnMemoryImage*);
void gcn_memory_image_release(GcnMemoryImage*);
size_t gcn_memory_image_size(const GcnMemoryImage*);
size_t gcn_memory_image_copied_bytes(const GcnMemoryImage*);
size_t gcn_memory_image_scanned_bytes(const GcnMemoryImage*);
#ifdef __cplusplus
}
#endif
#endif
