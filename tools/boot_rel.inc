/* SPDX-License-Identifier: MIT
 * Developer preparation only. SDK RELs with a terminal relocation stream.
 * Validate the resulting extent against the declared SHA-1 in boot_rel.py. */
#include <stdio.h>
extern _Noreturn void gcn_finish_boot_rel(DrNativeCpu*, bool);
static void observe_boot_rel(DrNativeCpu *cpu, u32 id) {
    const u32 start = cpu->gpr[3] - 0x80000000u;
    if (start >= cpu->mem1_size || cpu->mem1_size - start < 0x40) gcn_finish_boot_rel(cpu, false);
    const u8 *rel = cpu->mem1 + start;
    if (dr_native_read_be(rel, 4) != id) return;
    const u32 limit = cpu->mem1_size - start;
    const u32 table = dr_native_read_be(rel + 0x28, 4);
    const u32 bytes = dr_native_read_be(rel + 0x2c, 4);
    if (!bytes || bytes % 8 || table >= limit || bytes > limit - table) gcn_finish_boot_rel(cpu, false);
    u32 end = table + bytes;
    for (u32 i = table; i < table + bytes; i += 8) {
        u32 pos = dr_native_read_be(rel + i + 4, 4);
        do {
            if (pos > limit - 8) gcn_finish_boot_rel(cpu, false);
            pos += 8;
        } while (rel[pos - 6] != 203); /* R_DOLPHIN_END */
        if (pos > end) end = pos;
    }
    FILE *out = fopen("boot.rel", "wb");
    if (!out) gcn_finish_boot_rel(cpu, false);
    const bool complete = fwrite(rel, 1, end, out) == end;
    gcn_finish_boot_rel(cpu, fclose(out) == 0 && complete);
}
