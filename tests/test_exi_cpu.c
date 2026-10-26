/* SPDX-License-Identifier: MIT */
#include "exi/exi.h"
#include "cpu/cpu.h"
#include "memory/memory.h"
#include "cpu/native_code.h"
#include <stdio.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#c); return 1; } } while (0)
static CPUState cpu;
static GcnExi exi;
static void write_reg(u32 off, u32 value) {
    gcn_exi_write(&exi, &cpu, GCN_EXI_BASE + off, value, 4);
}
static u32 read_reg(u32 off) {
    return gcn_exi_read(&exi, &cpu, GCN_EXI_BASE + off, 4);
}
static void command(u32 word) {
    write_reg(0, 0); /* deselect resets the device command latch */
    write_reg(0, 0x100);
    write_reg(0x10, word);
    write_reg(0x0C, 0x35);
}

int main(void) {
    CHECK(cpu_init(&cpu));
    gcn_exi_init(&exi);
    u8 rom[64];
    for (u32 i = 0; i < sizeof rom; i++) rom[i] = (u8)(i * 3u);
    gcn_exi_set_rom(&exi, rom, sizeof rom, 0);
    memset(cpu.ram, 0xA5, 0x1000);
    command(8u << 6);
    write_reg(4, 0x800);
    write_reg(8, 32);
    write_reg(0x0C, 3);
    CHECK(memcmp(cpu.ram + 0x800, rom + 8, 32) == 0);
    CHECK(cpu.ram[0x7FF] == 0xA5 && cpu.ram[0x820] == 0xA5);
    CHECK((read_reg(0) & 8) && !(read_reg(0x0C) & 1));

    /* Clock observations still come from the real LLE caller's cycle count. */
    gcn_rtc_start(&exi.rtc, 100, 0);
    cpu.cycles = GCN_RTC_CORE_CLOCK_HZ * 2;
    command(0x20000000);
    write_reg(0x0C, 0x31);
    CHECK(read_reg(0x10) == 102);

    for (u32 i = 0; i < GCN_SRAM_SIZE_BYTES; i++) exi.sram[i] = (u8)(i ^ 0x5A);
    command(0x20000100);
    write_reg(4, 0x900);
    write_reg(8, GCN_SRAM_SIZE_BYTES);
    write_reg(0x0C, 3);
    CHECK(memcmp(cpu.ram + 0x900, exi.sram, GCN_SRAM_SIZE_BYTES) == 0);
    CHECK(cpu.ram[0x8FF] == 0xA5 && cpu.ram[0x940] == 0xA5);
    gcn_exi_free(&exi);
    cpu_free(&cpu);
    puts("LLE EXI caller: real ROM/SRAM DMA, RTC cycles and transfer completion passed");
    return 0;
}
