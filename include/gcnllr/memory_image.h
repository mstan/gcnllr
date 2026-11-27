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
bool gcn_memory_image_fingerprint(const GcnMemoryImage*,uint64_t*);
bool gcn_memory_image_restore(const GcnMemoryImage*,void*,size_t);
bool gcn_memory_image_retain(GcnMemoryImage*);
void gcn_memory_image_release(GcnMemoryImage*);
size_t gcn_memory_image_size(const GcnMemoryImage*);
size_t gcn_memory_image_copied_bytes(const GcnMemoryImage*);
#ifdef __cplusplus
}
#endif
#endif
