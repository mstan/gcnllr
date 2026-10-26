/* SPDX-License-Identifier: GPL-3.0-or-later
 * RecompCore ABI plus BlueWake's native FP/PSQ helpers, adapted from
 * third_party/bluewake/scripts/generate_composite.py. This imports semantic
 * conversion helpers, not an instruction decoder or interpreter execution.
 */
#ifndef GCNLLR_RECOMPCORE_CPU_H
#define GCNLLR_RECOMPCORE_CPU_H
#include "core/cpu.h"
#include "cpu_interpreter_private.h"

static inline bool ppc_fp_available_inline(CPUState* cpu, u32 cia) {
    return (cpu->msr & PPC_MSR_FP) != 0 || ppc_fp_available(cpu, cia);
}

static inline bool ppc_psq_load_inline(CPUState* cpu, u8 frD, u32 ea, bool w,
                                       u8 gqr, bool indexed, u32 cia) {
    const u32 g = cpu->gqr[gqr & 7u];
    if (((g >> 16) & 7u) != 0u || (!indexed && (cpu->hid2 & PPC_HID2_LSQE) == 0u))
        return ppc_psq_load(cpu, frD, ea, w, gqr, indexed, cia);
    cpu->fpr[frD] = f64_value(convert_to_double(mem_read32(cpu, ea)));
    cpu->ps1[frD] = w ? 1.0 : f64_value(convert_to_double(mem_read32(cpu, ea + 4u)));
    return true;
}

static inline bool ppc_psq_store_inline(CPUState* cpu, u8 frS, u32 ea, bool w,
                                        u8 gqr, bool indexed, u32 cia) {
    const u32 g = cpu->gqr[gqr & 7u];
    if ((g & 7u) != 0u || (!indexed && (cpu->hid2 & PPC_HID2_LSQE) == 0u))
        return ppc_psq_store(cpu, frS, ea, w, gqr, indexed, cia);
    mem_write32(cpu, ea, convert_to_single_ftz(f64_bits(cpu->fpr[frS])));
    if (!w) mem_write32(cpu, ea + 4u, convert_to_single_ftz(f64_bits(cpu->ps1[frS])));
    return true;
}
#endif
