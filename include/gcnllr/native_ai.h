/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef GCNLLR_NATIVE_AI_H
#define GCNLLR_NATIVE_AI_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Shared hardware device for either DSP engine. Elapsed time is in the
 * unchanged 486 MHz CPU domain. AI stream counting and AID DMA are distinct. */
typedef void (*GcnNativeAiIrq)(void*,bool);
typedef struct GcnNativeAi {
    uint32_t control,volume,counter,timing;
    uint64_t phase_x2;
    GcnNativeAiIrq irq;
    void* user;
} GcnNativeAi;
void gcn_native_ai_init(GcnNativeAi*,GcnNativeAiIrq,void*);
bool gcn_native_ai_read(const GcnNativeAi*,uint32_t offset,uint8_t size,uint64_t*);
bool gcn_native_ai_write(GcnNativeAi*,uint32_t offset,uint8_t size,uint64_t);
void gcn_native_ai_advance(GcnNativeAi*,uint32_t cpu_cycles);
uint64_t gcn_native_ai_deadline(const GcnNativeAi*);
uint32_t gcn_native_ai_dma_rate(const GcnNativeAi*);
#ifdef __cplusplus
}
#endif
#endif
