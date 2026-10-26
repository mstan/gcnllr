/* SPDX-License-Identifier: MIT */
#include "gcnllr/recompcore_firmware.h"
#include "gxruntime/guest_memory_dirty.h"
#include "descramble_core.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(c) do { if (!(c)) { fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#c); return 1; } } while (0)
static CPUState cpu;
static GcnRecompcoreFirmware* firmware;
static int failures;
static unsigned before_count, written_count;
static u32 before_address, before_size;
static u64 before_status, after_status;
static u8 old_byte;

static void before(u32 address, u32 size, void* user) {
    (void)user;
    before_count++;
    before_address = address;
    before_size = size;
    old_byte = cpu.ram[address];
    if (!gcn_recompcore_firmware_read(firmware, 0xCC006800u, 4, &before_status)) failures++;
}

static void written(void* user, u32 address, u32 size) {
    (void)user;
    written_count++;
    if (address != 0x81300000u || size != 0x16FFE0u) failures++;
    if (!gcn_recompcore_firmware_read(firmware, 0xCC006800u, 4, &after_status)) failures++;
}

static int write_reg(u32 address, u32 value) {
    return gcn_recompcore_firmware_write(firmware, address, 4, value, 100u);
}

int main(void) {
    CHECK(cpu_init(&cpu));
    memset(cpu.ram, 0xA5, cpu.ram_size);
    u8* raw = calloc(1, 0x200000u);
    CHECK(raw);
    for (u32 i = 0; i < 0x100; i++) raw[i] = (u8)(i * 7u + 3u);
    /* Outside the scrambled body, real mask-ROM bytes are served verbatim. */
    for (u32 i = 0x1B0000; i < 0x200000; i++) raw[i] = (u8)(i * 7u + 3u);
    u8* expected = malloc(0x200000u);
    CHECK(expected);
    memcpy(expected, raw, 0x200000u);
    ipl_descramble(expected + IPL_SCRAMBLE_START, IPL_SCRAMBLE_END - IPL_SCRAMBLE_START);
    GcnFirmwareConfig config = {0};
    config.cpu = &cpu;
    config.scrambled_ipl = raw;
    config.ipl_size = 0x200000u;
    config.written = written;
    firmware = gcn_recompcore_firmware_create(&config);
    CHECK(firmware);
    /* Input lifetime is independent of the live firmware device. */
    memset(raw, 0xCC, 0x200000u);
    free(raw);
    cpu.pc = 0x80003140u;
    cpu.gpr[1] = 0x12345678u;
    gcn_recompcore_firmware_reset_cpu(firmware);
    CHECK(cpu.pc == 0xFFF00100u && cpu.msr == PPC_MSR_IP && cpu.gpr[1] == 0);
    CHECK(cpu.ram[0x31] == 0 && cpu.ram[0x100] == 0 && cpu.ram[0x2000] == 0);
    CHECK(cpu.ram[0x1300000] == 0); /* no captured IPL payload installed */
    memset(cpu.ram, 0xA5, cpu.ram_size); /* bounds sentinel for the DMA check */
    u64 value = 0;
    CHECK(gcn_recompcore_firmware_read(firmware, 0xFFF00000u, 8, &value));
    CHECK(value == 0x030A11181F262D34ull);
    CHECK(!gcn_recompcore_firmware_read(firmware, 0xFFFFFFFFu, 8, &value));
    CHECK(!gcn_recompcore_firmware_write(firmware, 0xFFF00100u, 4, 0, 0));
    CHECK(!gcn_recompcore_firmware_read(firmware, 0xCC006800u, 2, &value));
    CHECK(!gcn_recompcore_firmware_write(firmware, 0xCC006801u, 4, 0, 0));

    /* Real BS1 EXI transaction shape: command 0x820<<6, then DMA the entire
     * BS2 body into the actual RecompCore MEM1 allocation at 0x81300000. */
    CHECK(write_reg(0x0C006800u, 0x100u));
    CHECK(write_reg(0x0C006810u, 0x820u << 6));
    CHECK(write_reg(0x0C00680Cu, 0x35u));
    CHECK(write_reg(0x0C006800u, 0x108u)); /* acknowledge command completion */
    CHECK(write_reg(0x0C006804u, 0x01300000u));
    CHECK(write_reg(0x0C006808u, 0x16FFE0u));
    g_mem_write_journal = before;
    g_mem_write_journal_user = NULL;
    CHECK(write_reg(0x0C00680Cu, 3u));
    CHECK(before_count == 1 && written_count == 1 && failures == 0);
    CHECK(before_address == 0x01300000u && before_size == 0x16FFE0u && old_byte == 0xA5);
    CHECK((before_status & 8u) == 0 && (after_status & 8u) == 0);
    CHECK(gcn_recompcore_firmware_read(firmware, 0xCC006800u, 4, &value));
    CHECK((value & 8u) != 0); /* memory publication precedes transfer completion */
    CHECK(cpu.ram[0x1300000 - 1] == 0xA5 && cpu.ram[0x146FFE0] == 0xA5);
    CHECK(memcmp(cpu.ram + 0x1300000u, expected + 0x820u, 0x16FFE0u) == 0);
    for (u32 i = 0; i < 0x100000u; i += 8) {
        CHECK(gcn_recompcore_firmware_read(firmware, 0xFFF00000u + i, 8, &value));
        CHECK(value == read_be64(expected + i));
    }
    free(expected);
    u64 epoch = 0;
    CHECK(dol_guest_memory_write_epoch(0x81300000u, 32, &epoch) && epoch > 0);
    GcnFirmwareStats stats = gcn_recompcore_firmware_stats(firmware);
    CHECK(stats.dma_writes == 1 && stats.dma_bytes == 0x16FFE0u);
    CHECK(stats.exi_writes == 7 && stats.rom_reads > 100000);
    g_mem_write_journal = NULL;
    gcn_recompcore_firmware_destroy(firmware);
    cpu_free(&cpu);
    puts("RecompCore firmware: real reset state, native MEM1 EXI DMA, ROM bounds and publication ordering passed");
    return 0;
}
