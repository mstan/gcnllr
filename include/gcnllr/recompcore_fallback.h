/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_RECOMPCORE_FALLBACK_H
#define GCNLLR_RECOMPCORE_FALLBACK_H
#include "core/cpu.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct GcnNativeFallback {
    u64 instructions;
} GcnNativeFallback;
/* Real interpreter execution on the live CPU and observed memory bus. */
bool gcn_native_fallback_step(CPUState*,GcnNativeFallback*);
bool gcn_native_fallback_instruction(CPUState*,GcnNativeFallback*,u32 raw,u32 cia);
#ifdef __cplusplus
}
#endif
#endif
