/* SPDX-License-Identifier: MIT
 * Synthetic timing owner for the generated access contract. CPU and memory
 * behavior come from the real runtime; no game/firmware input is required. */
#ifndef GCN_NATIVE_ACCESS_FIXTURE_CPU_H
#define GCN_NATIVE_ACCESS_FIXTURE_CPU_H
#include "cpu/cpu.h"
typedef struct {
    s64 cycle_budget,cycle_deadline_budget,downcount;
    u32 cycle_observation_suffix;
    u64 accounted;
} GcnDonorTiming;
extern GcnDonorTiming gcn_donor_timing;
#endif
