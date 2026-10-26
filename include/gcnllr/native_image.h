/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_NATIVE_IMAGE_H
#define GCNLLR_NATIVE_IMAGE_H
#include "core/cpu.h"
typedef struct GcnNativeImage {
    u32 start,size;
    const u8* source;
    int (*dispatch)(CPUState*,u32);
    bool verified;
    u64 calls,verifications,rejections;
    /* Only for generated bodies that check each static instruction word
     * before executing it. Their adjacent mutable data need not be frozen. */
    bool instruction_guarded;
} GcnNativeImage;
/* Source bytes are compiler input only. Entry requires the guest loader to
 * have installed them in actual MEM1. I-cache/DMA invalidation revokes entry. */
bool gcn_native_image_call(GcnNativeImage*,CPUState*);
void gcn_native_image_invalidate(GcnNativeImage*,u32 address,u32 size);
#endif
