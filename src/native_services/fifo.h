/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_NATIVE_FIFO_H
#define GCNLLR_NATIVE_FIFO_H
#include "cpu/cpu.h"
#include "cp/cp.h"
/* Build-selected HLE: snapshot the actual FIFO in bounded batches. Guest CP
 * pointers/breakpoints still own consumption; parser/PE effects use these
 * bytes, never a fabricated completion. Explicit observation drains force it. */
#define GCNLLR_FIFO_QUANTUM 6144u
#define GCNLLR_FIFO_BATCH 16384u
typedef int (*GcnNativeFifoSubmit)(const u8*,u32);
typedef struct {
    CPUState* cpu;
    GcnCp* cp;
    GcnNativeFifoSubmit submit;
    u64 elapsed;
    u8 bytes[GCNLLR_FIFO_BATCH];
} GcnNativeFifo;
void gcn_native_fifo_init(GcnNativeFifo*,CPUState*,GcnCp*,GcnNativeFifoSubmit);
int gcn_native_fifo_tick(GcnNativeFifo*,u32 cycles);
int gcn_native_fifo_drain(GcnNativeFifo*);
#endif
