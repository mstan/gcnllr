/* SPDX-License-Identifier: MIT
 * Synthetic generated-code ABI for the direct-transfer contract test. */
#include "cpu/cpu.h"
typedef void (*DolRecompFunction)(CPUState*);
typedef struct {s64 cycle_budget,downcount;} FixtureTiming;
extern FixtureTiming gcn_donor_timing;
extern unsigned bw_direct_depth;
DolRecompFunction dolrecomp_find_original(u32);
int gcn_donor_service_try(CPUState*,u32);
