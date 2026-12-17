/* SPDX-License-Identifier: MIT */
#pragma once
#include "backend/native_function_fp.h"
#include "gcnllr/native_gx.h"
#include <math.h>

bool gcn_native_keyboard_mouse(DrNativeCpu*, u32 port, u32 consume,
                               GcnllrKeyboardMouseInput*);

/* Z-up, row-major 3x4 actor transforms. Apply the relative heading to the
 * basis only. The caller owns pose eligibility, dirty flags and pitch limits. */
static inline void gcn_mouse_rotate_z(DrNativeCpu* cpu, u8* mem, u32 transform, float angle) {
    if (!isfinite(angle) || angle == 0.f) return;
    const float c = cosf(angle), s = sinf(angle);
    for (u32 i = 0; i < 12; i += 4) {
        const u32 x = transform + i, y = x + 16;
        const float a = dr_native_float32(dr_native_memory_read(cpu, mem, x, 4, true, cpu->work));
        const float b = dr_native_float32(dr_native_memory_read(cpu, mem, y, 4, true, cpu->work));
        dr_native_memory_write(cpu, mem, x, 4, dr_native_float32_bits(c*a - s*b), true, cpu->work);
        dr_native_memory_write(cpu, mem, y, 4, dr_native_float32_bits(s*a + c*b), true, cpu->work);
    }
}
