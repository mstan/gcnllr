/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef GCNLLR_RECOMPCORE_CLOCK_H
#define GCNLLR_RECOMPCORE_CLOCK_H
#include "core/cpu.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct GcnNativeClock {
    u64 remainder,expiries,deliveries;
    u32 decrementer;
    bool decrementer_pending;
} GcnNativeClock;
void gcn_native_clock_init(GcnNativeClock*);
void gcn_native_clock_advance(GcnNativeClock*,CPUState*,u64 cycles);
bool gcn_native_clock_peek_timebase(const GcnNativeClock*,const CPUState*,u64* timebase);
void gcn_native_clock_write_decrementer(GcnNativeClock*,u32 value);
bool gcn_native_clock_deliver(GcnNativeClock*,CPUState*);
u64 gcn_native_clock_deadline(const GcnNativeClock*);
#ifdef __cplusplus
}
#endif
#endif
