/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_RECOMPCORE_FIRMWARE_H
#define GCNLLR_RECOMPCORE_FIRMWARE_H
#include "core/cpu.h"
#include "exi/exi.h"
#include "memcard/memcard.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct GcnRecompcoreFirmware GcnRecompcoreFirmware;
typedef void (*GcnFirmwareIrqFn)(void* user, bool asserted);
typedef void (*GcnFirmwareWrittenFn)(void* user, u32 address, u32 size);

typedef struct GcnFirmwareConfig {
    CPUState* cpu;             /* borrowed actual RecompCore state and MEM1 */
    const u8* scrambled_ipl;   /* copied/descrambled once; never installed in RAM */
    u32 ipl_size;
    bool hle_boot;              /* no IPL bytes, keep EXI devices */
    void* user;
    GcnFirmwareIrqFn exi_irq;
    GcnFirmwareWrittenFn written;
    bool (*link_idle)(void* user); /* service the local window during peer pause */
    const char* memory_card[2]; /* existing raw images; NULL means empty slot */
    const char* sram_path;      /* persistent combined RTC and SRAM image */
    u32 fixed_rtc;              /* shared cold-start epoch, or zero for normal boot */
    bool volatile_card_a;      /* identical formatted RAM-backed Slot A */
    /* Session playback: console media a recording captured. Each image is
     * copied into a volatile card with no backing file, and SRAM/RTC replace
     * the defaults and the host clock sample. Excludes memory_card/sram_path. */
    const u8* volatile_card_image[2];
    u32 volatile_card_size[2];
    const u8* initial_sram;    /* GCN_SRAM_SIZE_BYTES (64), or NULL */
    u32 initial_rtc;
    bool initial_rtc_running;
} GcnFirmwareConfig;

/* The console media this firmware opened, exactly as the guest first sees
 * them: SRAM (including card unlock identities), the RTC start value and each
 * card's raw image. Borrowed; valid until the guest runs. */
typedef struct GcnFirmwareMedia {
    const u8* sram;
    u32 rtc_counter;
    bool rtc_running;
    const u8* card[2];
    u32 card_size[2];
} GcnFirmwareMedia;
bool gcn_recompcore_firmware_media(const GcnRecompcoreFirmware*,GcnFirmwareMedia*);

typedef struct GcnFirmwareStats {
    u64 rom_reads;
    u64 exi_reads;
    u64 exi_writes;
    u64 dma_writes;
    u64 dma_bytes;
    u64 irq_changes;
    u64 card_transactions;
    u64 card_flushes;
    bool persistence_failed;
} GcnFirmwareStats;

/* Console-device state for isolated profiles with volatile SRAM and volatile card
 * slots. A snapshot never contains host paths, ROM bytes, or callbacks. */
typedef struct GcnFirmwareState {
    GcnBba bba;
    u8 link_started;
    GcnExiChannel channels[GCN_EXI_CHANNELS];
    u8 sram[GCN_SRAM_SIZE_BYTES];
    u32 rtc_counter;
    u64 rtc_anchor_cycles,last_flush;
    u32 rom_offset[GCN_EXI_CHANNELS],dev_pos[GCN_EXI_CHANNELS];
    u8 op[GCN_EXI_CHANNELS],prev_cs[GCN_EXI_CHANNELS],have_cmd[GCN_EXI_CHANNELS];
    u8 rtc_running,irq;
    u32 card_bytes[2];
    u8 transaction[2][sizeof(GcnMemcard)-offsetof(GcnMemcard,command)];
} GcnFirmwareState;
bool gcn_recompcore_link_field(GcnRecompcoreFirmware*,u64 field);
bool gcn_recompcore_link_paused(GcnRecompcoreFirmware*);
bool gcn_recompcore_linked(const GcnRecompcoreFirmware*);
bool gcn_recompcore_install_volatile_card(GcnRecompcoreFirmware*,u32,const u8*,u32);
bool gcn_recompcore_firmware_capture(const GcnRecompcoreFirmware*,GcnFirmwareState*);
/* The machine restores the corresponding latched PI interrupt state. */
bool gcn_recompcore_firmware_restore(GcnRecompcoreFirmware*,const GcnFirmwareState*);

GcnRecompcoreFirmware* gcn_recompcore_firmware_create(const GcnFirmwareConfig* config);
void gcn_recompcore_firmware_destroy(GcnRecompcoreFirmware* firmware);
/* Initial cold CPU/MEM1 reset for a newly created firmware device. The machine
 * owner resets the other providers. No DOL load, low-memory setup, vector
 * installation, RAM snapshot, linked REL data or title entry-point jump. */
void gcn_recompcore_firmware_reset_cpu(GcnRecompcoreFirmware* firmware);
bool gcn_recompcore_firmware_read(GcnRecompcoreFirmware* firmware,
                                  u32 address, u8 size, u64* value);
bool gcn_recompcore_firmware_write(GcnRecompcoreFirmware* firmware,
                                   u32 address, u8 size, u64 value, u64 core_cycles);
GcnFirmwareStats gcn_recompcore_firmware_stats(const GcnRecompcoreFirmware* firmware);
/* Periodic coalesced file flush; force on normal/diagnostic shutdown. */
bool gcn_recompcore_firmware_flush(GcnRecompcoreFirmware*,u64 core_cycles,bool force);
u64 gcn_recompcore_firmware_deadline(const GcnRecompcoreFirmware*,u64 core_cycles);
/* Read-only backing for native-code identity checks and boot validation.
 * This never installs bytes in guest memory. */
bool gcn_recompcore_firmware_rom(const GcnRecompcoreFirmware* firmware,
                                u32 offset, u32 size, const u8** bytes);

#ifdef __cplusplus
}
#endif
#endif
