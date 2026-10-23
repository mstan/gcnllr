/* SPDX-License-Identifier: MIT */
#include "cpu/rel_module.h"
#include "cpu/native_code.h"
#include <stdio.h>
#include <stdlib.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "line %d: %s\n", __LINE__, #x); return 1; } } while (0)
static const u32 words[] = {0x38600000u, 0x48000001u};
static const u32 masks[] = {0xFFFF0000u, 0xFC000003u};
static void native(CPUState* cpu) {
    u32 pc = cpu->native_pc_bias + 0x10000000u;
    cpu->gpr[3] = (u32)(s32)(s16)gcn_rel_instruction_word(cpu, pc);
    u32 instruction = gcn_rel_instruction_word(cpu, pc + 4u);
    cpu->lr = pc + 8u;
    cpu->pc = pc + 4u + (u32)((s32)((instruction & 0x03FFFFFCu) << 6) >> 6);
    cpu->cycles += 2;
}
static const GcnRelChunk chunks[] = {{0, 8, native}};
static const GcnRelSection catalog[] = {{7, 1, 8, 0x10000000, "fixture", words, masks, chunks, 1}};
static void put(CPUState* cpu, u32 at, u32 value) {
    u8* p = cpu->ram + at - GC_RAM_BASE;
    p[0] = value >> 24; p[1] = value >> 16; p[2] = value >> 8; p[3] = value;
    gcn_native_code_invalidate(at, 4);
}
static void install(CPUState* cpu, u32 code) {
    u32 header = GC_RAM_BASE + 0x8000, table = header + 0x4c;
    put(cpu, GC_RAM_BASE + 0x30c8, header);
    put(cpu, header, 7); put(cpu, header + 4, 0);
    put(cpu, header + 12, 2); put(cpu, header + 16, table); put(cpu, header + 28, 3);
    put(cpu, table + 8, code | 1u); put(cpu, table + 12, 8);
    put(cpu, code, 0x3860FFF9u); put(cpu, code + 4, 0x4BFFFFFDu);
}
int main(void) {
    CPUState cpu;
    CHECK(cpu_init(&cpu));
    gcn_rel_set_catalog(catalog, 1);
    u32 code = GC_RAM_BASE + 0x12000;
    install(&cpu, code); cpu.pc = code;
    CHECK(gcn_rel_call(&cpu, code));
    CHECK(cpu.gpr[3] == (u32)-7 && cpu.pc == code && cpu.lr == code + 8);
    CHECK(cpu.native_pc_bias == 0);
    GcnRelStats before,after;
    gcn_rel_stats(&before);
    put(&cpu,code+16,123); /* unrelated data shares the executable's page */
    CHECK(gcn_rel_call(&cpu,code));gcn_rel_stats(&after);
    CHECK(after.verifications==before.verifications);
    CHECK(!gcn_rel_call(&cpu, code & 0x1FFFFFFFu));
    CHECK(!gcn_rel_call(&cpu, code | 0x40000000u));
    CHECK(!gcn_rel_call(&cpu, code + 1));
    put(&cpu, code, 0x38600021u); cpu.pc = code;
    CHECK(gcn_rel_call(&cpu, code) && cpu.gpr[3] == 33);
    put(&cpu, code, 0x38800021u); cpu.pc = code;
    CHECK(!gcn_rel_call(&cpu, code)); /* changed destination register must fail */
    code += 0x2000; install(&cpu, code); cpu.pc = code;
    CHECK(gcn_rel_call(&cpu, code) && cpu.pc == code && cpu.lr == code + 8);
    cpu.ram[code-GC_RAM_BASE+1]=0x80; /* device-DMA-style mutation, no store helper */
    gcn_native_code_content_dirty(code,4);
    CHECK(!gcn_rel_call(&cpu,code));
    install(&cpu,code);
    CHECK(gcn_rel_call(&cpu,code));
    put(&cpu, GC_RAM_BASE + 0x8000 + 16, 0xFFFFFFFCu);
    gcn_rel_reset(); cpu.pc = code;
    CHECK(!gcn_rel_call(&cpu, code)); /* invalid guest section table */
    cpu_free(&cpu);
    return 0;
}
