/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_MEMORY_IMAGE_H
#define GCNLLR_MEMORY_IMAGE_H
#include <stdbool.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct GcnMemoryImage GcnMemoryImage;
/* Single-owner-thread immutable byte images. The caller parks all writers.
 * Every byte is compared, so direct CPU, DMA, GPU, HLE and mod writers need
 * no new write barrier. Equal pages share storage; changed pages are copied.
 * previous is borrowed only during capture. Images outlive their ancestors. */
GcnMemoryImage* gcn_memory_image_capture(const void*,size_t,const GcnMemoryImage* previous);
bool gcn_memory_image_restore(const GcnMemoryImage*,void*,size_t);
bool gcn_memory_image_retain(GcnMemoryImage*);
void gcn_memory_image_release(GcnMemoryImage*);
size_t gcn_memory_image_size(const GcnMemoryImage*);
size_t gcn_memory_image_copied_bytes(const GcnMemoryImage*);
#ifdef __cplusplus
}
#endif
#endif
