/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_NATIVE_MACHINE_H
#define GCNLLR_NATIVE_MACHINE_H
#include "cpu/cpu.h"
#include "cp/cp.h"
#include "pe/pe.h"
void gcn_native_gx_machine_init(CPUState*,GcnCp*,GcnPe*);
int gcn_native_gx_machine_fifo(const u8*,u32);
void gcn_native_gx_machine_tick(u32 cycles);
void gcn_native_gx_machine_drain(void);
void gcn_native_gx_machine_shutdown(void);
int gcn_native_gx_machine_peek(int depth,u16 x,u16 y,u32* value);
void gcn_gx_native_bp(u32 reg,u32 value);
#endif
