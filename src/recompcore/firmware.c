/* SPDX-License-Identifier: GPL-3.0-or-later
 * Native RecompCore firmware boundary. The functioning EXI/RTC/card device
 * model is reused directly; no legacy CPU state or memory bus is executed.
 * See third_party/lle/runtime/include/exi/exi.h for retained provenance.
 */
#include "gcnllr/recompcore_firmware.h"
#include "gcnllr/native_card.h"
#include "gcnllr/memory_access.h"
#include "exi/exi.h"
#include "gxruntime/guest_memory_dirty.h"
#include "ipl_sram.h"
#if GCNLLR_HLE_BOOT
#include "disc_fonts.h"
#endif
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <io.h>
#include <fcntl.h>
#else
#include <unistd.h>
#endif

struct GcnRecompcoreFirmware {
    GcnFirmwareConfig config;
    GcnExi exi;
    GcnBba bba;
    int link_in,link_out;
    unsigned link_count;
    u64 tx,rx;
    GcnFirmwareStats stats;
    bool irq;
    GcnNativeCard* cards[2];
    u64 last_flush;
};
#include "local_link.inc"
/* Card unlock identity is console-side SRAM device state, adapted from the
 * existing LLE boot host's set_card_flash_id (Dolphin Sram.cpp derivation).
 * This installs no guest globals; real IPL/CARD code reads it over EXI. */
static void card_flash_id(GcnExi* exi,u32 slot,const u8* header) {
    u8* id=exi->sram+0x14+slot*12;u64 random=read_be64(header+12);u8 sum=0;
    for(u32 i=0;i<12;i++) {
        random=(random*0x41C64E6Dull+0x3039ull)>>16;
        id[i]=(u8)(header[i]-(u8)random);sum=(u8)(sum+id[i]);
        random=((random*0x41C64E6Dull+0x3039ull)>>16)&0x7FFFull;
    }
    exi->sram[0x3A+slot]=(u8)~sum;
}

static void irq(void* user, int level) {
    GcnRecompcoreFirmware* f = user;
    bool asserted = level != 0;
    if (asserted != f->irq) {
        f->stats.irq_changes++;
        f->irq = asserted;
    }
    /* Re-publish a level even if unchanged: PI may have been acknowledged. */
    if (f->config.exi_irq) f->config.exi_irq(f->config.user, asserted);
}

static void trace_card(void* user, u32 pc, u32 channel, u32 command, u32 rw,
                       bool dma, u32 address, u32 length, u32 data) {
    GcnRecompcoreFirmware* f = user;
    (void)pc; (void)channel; (void)command; (void)rw;
    (void)dma; (void)address; (void)length; (void)data;
    f->stats.card_transactions++;
}

static u8* resolve(void* user, u32 address, u32* available) {
    GcnRecompcoreFirmware* f = user;
    CPUState* cpu = f->config.cpu;
    const u32 offset = (address & ~0x40000000u) - GC_RAM_BASE;
    *available = 0;
    /* DMA is physical MEM1. No linked REL aliases or external device storage
     * may replace the bytes into which the real boot/device transfers write. */
    if (offset >= cpu->ram_size) return NULL;
    *available = cpu->ram_size - offset;
    return cpu->ram + offset;
}

static void before_write(void* user, u32 address, u32 size) {
    (void)user;
    if (g_mem_write_journal)
        g_mem_write_journal(address & 0x3FFFFFFFu, size, g_mem_write_journal_user);
}
static bool prepare(void* user,u32 address,u32 size,bool writing) {
    GcnRecompcoreFirmware* f=user;u32 available;
    const u8* p=resolve(user,address,&available);
    return p && size<=available && gcn_native_memory_prepare_pointer(
        f->config.cpu->ram,f->config.cpu->ram_size,p,size,writing);
}

static void written(void* user, u32 address, u32 size) {
    GcnRecompcoreFirmware* f = user;
    f->stats.dma_writes++;
    f->stats.dma_bytes += size;
    dol_guest_memory_dirty_mark(address, size);
    if (f->config.written) f->config.written(f->config.user, address, size);
}

static void persist_sram(void* user) {
    GcnRecompcoreFirmware* f = user;
    u8 image[GCN_EXI_PERSIST_FILE_SIZE];
    write_be32(image, f->exi.rtc.counter);
    memcpy(image + 4, f->exi.sram, GCN_SRAM_SIZE_BYTES);
    if (!gcn_native_persist_bytes(f->config.sram_path, image, sizeof(image))) {
        f->stats.persistence_failed = true;
        fprintf(stderr, "[system-sram] write failed: %s\n", f->config.sram_path);
    }
}

GcnRecompcoreFirmware* gcn_recompcore_firmware_create(const GcnFirmwareConfig* config) {
    if (!config || !config->cpu || !config->cpu->ram ||
        (config->hle_boot ? (config->scrambled_ipl || config->ipl_size) :
          (!config->scrambled_ipl || config->ipl_size != 0x200000u)) ||
        (config->volatile_card_a && config->memory_card[0])) return NULL;
    for (u32 slot = 0; slot < 2; slot++)
        if (config->volatile_card_image[slot] &&
            (config->memory_card[slot] || (slot == 0 && config->volatile_card_a))) return NULL;
    if (config->initial_sram && (config->sram_path || config->fixed_rtc)) return NULL;
    GcnRecompcoreFirmware* f = calloc(1, sizeof(*f));
    if (!f) return NULL;
    f->config = *config;
    f->config.scrambled_ipl = NULL; /* never retain the caller's temporary bytes */
    gcn_exi_init(&f->exi);
    /* Shared console settings for either boot provider. */
    bluewake_ipl_sram_defaults(f->exi.sram);
    if(config->initial_sram) {
        /* Recorded console media: the guest's only host-derived clock input
         * is this start value; afterwards the RTC advances from guest cycles. */
        gcn_exi_set_sram(&f->exi,config->initial_sram);
        if(config->initial_rtc_running)gcn_rtc_start(&f->exi.rtc,config->initial_rtc,0);
        else gcn_exi_set_rtc(&f->exi,config->initial_rtc);
    } else if(config->fixed_rtc)gcn_exi_set_rtc(&f->exi,config->fixed_rtc);
    else gcn_exi_sync_rtc_from_host(&f->exi,0);
    if (config->sram_path) {
        FILE* saved = fopen(config->sram_path, "rb");
        if (saved) {
            u8 sram[GCN_SRAM_SIZE_BYTES];
            u32 rtc;
            fclose(saved);
            if (!gcn_exi_persist_load(config->sram_path, &rtc, sram)) {
                fprintf(stderr, "[system-native] invalid SRAM image: %s\n", config->sram_path);
                gcn_recompcore_firmware_destroy(f);
                return NULL;
            }
            gcn_exi_set_sram(&f->exi, sram);
            /* SRAM contains the SDK's user-adjusted time bias. A local console
             * samples the live clock on each boot, including returning profiles.
             * Keep recorded sessions and peer epochs independent of host time. */
            if(!config->hle_boot)gcn_exi_set_rtc(&f->exi, rtc);
        } else if (errno != ENOENT) {
            fprintf(stderr, "[system-sram] open failed: %s\n", config->sram_path);
            gcn_recompcore_firmware_destroy(f);
            return NULL;
        }
        gcn_exi_set_persist(&f->exi, persist_sram, f);
    }
#if GCNLLR_HLE_BOOT
    if(config->hle_boot)gcn_exi_set_rom(&f->exi,disc_fonts,sizeof(disc_fonts),0x1aff00u);
#endif
    if (!config->hle_boot && !gcn_exi_set_rom_scrambled(&f->exi, config->scrambled_ipl, config->ipl_size)) {
        free(f);
        return NULL;
    }
    gcn_exi_set_irq(&f->exi, irq, f);
    if(!link_attach(f)) {
        gcn_recompcore_firmware_destroy(f);
        return NULL;
    }
    f->exi.trace_card = trace_card;
    f->exi.trace_user = f;
    for(u32 slot=0;slot<2;slot++) {
        const bool blank=slot==0 && config->volatile_card_a;
        const u8* image=config->volatile_card_image[slot];
        if(!blank && !image && !config->memory_card[slot])continue;
        f->cards[slot]=blank ? gcn_native_card_open_volatile_blank() :
            image ? gcn_native_card_open_volatile_image(image,config->volatile_card_size[slot]) :
            gcn_native_card_open(config->memory_card[slot]);
        if(!f->cards[slot]){gcn_recompcore_firmware_destroy(f);return NULL;}
        GcnMemcard* device=gcn_native_card_device(f->cards[slot]);
        card_flash_id(&f->exi,slot,device->data);
        gcn_exi_set_memcard(&f->exi,slot,device);
    }
    return f;
}

bool gcn_recompcore_firmware_media(const GcnRecompcoreFirmware* f,GcnFirmwareMedia* media) {
    if(!f || !media)return false;
    memset(media,0,sizeof(*media));
    media->sram=f->exi.sram;
    media->rtc_counter=f->exi.rtc.counter;
    media->rtc_running=f->exi.rtc.running!=0;
    for(u32 slot=0;slot<2;slot++) {
        GcnMemcard* device=gcn_native_card_device(f->cards[slot]);
        if(!device)continue;
        media->card[slot]=device->data;
        media->card_size[slot]=device->size_bytes;
    }
    return true;
}

void gcn_recompcore_firmware_destroy(GcnRecompcoreFirmware* f) {
    if (!f) return;
    link_close(f);
    gcn_exi_free(&f->exi);
    for(u32 slot=0;slot<2;slot++)gcn_native_card_close(f->cards[slot]);
    free(f);
}
u64 gcn_recompcore_firmware_deadline(const GcnRecompcoreFirmware* f,u64 cycles) {
    if(!f || f->stats.persistence_failed || cycles<f->last_flush)return 1;
    const u64 elapsed=cycles-f->last_flush;
    return elapsed>=486000000ull?1:486000000ull-elapsed;
}
bool gcn_recompcore_firmware_flush(GcnRecompcoreFirmware* f,u64 cycles,bool force) {
    if(!f)return false;
    if(f->stats.persistence_failed)return false;
    if(!force && cycles-f->last_flush<486000000ull)return true;
    f->last_flush=cycles;
    for(u32 slot=0;slot<2;slot++)if(f->config.memory_card[slot] && gcn_native_card_device(f->cards[slot])->dirty) {
        if(!gcn_native_card_flush(f->cards[slot])){f->stats.persistence_failed=true;return false;}
        f->stats.card_flushes++;
    }
    if (force && f->config.sram_path) {
        gcn_exi_rtc_latch(&f->exi, cycles);
        persist_sram(f);
    }
    return !f->stats.persistence_failed;
}

static bool volatile_profile(const GcnRecompcoreFirmware* f) {
    return f && !f->config.sram_path && !f->config.memory_card[0] && !f->config.memory_card[1] &&
        !f->stats.persistence_failed;
}

bool gcn_recompcore_install_volatile_card(GcnRecompcoreFirmware* f,u32 slot,const u8* data,u32 size) {
    if(!volatile_profile(f) || slot>1 || f->cards[slot])return false;
    f->cards[slot]=gcn_native_card_open_volatile_image(data,size);
    if(!f->cards[slot])return false;
    gcn_exi_set_memcard(&f->exi,slot,gcn_native_card_device(f->cards[slot]));
    return true;
}

bool gcn_recompcore_firmware_capture(const GcnRecompcoreFirmware* f,GcnFirmwareState* state) {
    if(!state || !volatile_profile(f))return false;
    const GcnExi* exi=&f->exi;
    memset(state,0,sizeof(*state));
    memcpy(state->channels,exi->channels,sizeof(state->channels));
    for(u32 i=0;i<2;i++)if(f->cards[i]) {
        const GcnMemcard* card=gcn_native_card_device(f->cards[i]);
        state->card_bytes[i]=card->size_bytes;
        memcpy(state->transaction[i],&card->command,sizeof state->transaction[i]);
    }
    state->bba=f->bba;
    state->link_started=link_started;
    memcpy(state->sram,exi->sram,sizeof(state->sram));
    memcpy(state->rom_offset,exi->rom_offset,sizeof(state->rom_offset));
    memcpy(state->dev_pos,exi->dev_pos,sizeof(state->dev_pos));
    memcpy(state->prev_cs,exi->prev_cs,sizeof(state->prev_cs));
    for(u32 channel=0;channel<GCN_EXI_CHANNELS;channel++) {
        state->op[channel]=(u8)exi->op[channel];
        state->have_cmd[channel]=(u8)exi->have_cmd[channel];
    }
    state->rtc_counter=exi->rtc.counter;
    state->rtc_anchor_cycles=exi->rtc.anchor_cycles;
    state->rtc_running=exi->rtc.running!=0;
    state->last_flush=f->last_flush;
    state->irq=(u8)f->irq;
    return true;
}

bool gcn_recompcore_firmware_restore(GcnRecompcoreFirmware* f,const GcnFirmwareState* state) {
    if(!state || !volatile_profile(f) || state->rtc_running>1 || state->irq>1)return false;
    for(u32 channel=0;channel<GCN_EXI_CHANNELS;channel++) {
        if(state->op[channel]>GCN_EXI_OP_SRAM_WRITE || state->prev_cs[channel]>7 ||
            state->have_cmd[channel]>1)return false;
    }
    GcnExi* exi=&f->exi;
    if(state->bba.endpoint!=f->bba.endpoint || state->bba.queued>sizeof f->bba.outbound)return false;
    for(u32 i=0;i<2;i++) {
        GcnMemcard* card=gcn_native_card_device(f->cards[i]);
        if(state->card_bytes[i]!=(card ? card->size_bytes : 0))return false;
        if(card)memcpy(&card->command,state->transaction[i],sizeof state->transaction[i]);
    }
    f->bba=state->bba;
    link_started=state->link_started;
    memcpy(exi->channels,state->channels,sizeof(state->channels));
    memcpy(exi->sram,state->sram,sizeof(state->sram));
    memcpy(exi->rom_offset,state->rom_offset,sizeof(state->rom_offset));
    memcpy(exi->dev_pos,state->dev_pos,sizeof(state->dev_pos));
    memcpy(exi->prev_cs,state->prev_cs,sizeof(state->prev_cs));
    for(u32 channel=0;channel<GCN_EXI_CHANNELS;channel++) {
        exi->op[channel]=state->op[channel];
        exi->have_cmd[channel]=state->have_cmd[channel];
    }
    exi->rtc.counter=state->rtc_counter;
    exi->rtc.anchor_cycles=state->rtc_anchor_cycles;
    exi->rtc.running=state->rtc_running;
    f->last_flush=state->last_flush;
    exi->irq_level=state->irq;
    f->irq=state->irq!=0;
    return true;
}

void gcn_recompcore_firmware_reset_cpu(GcnRecompcoreFirmware* f) {
    if (!f) return;
    cpu_reset(f->config.cpu);
    f->config.cpu->pc = 0xFFF00100u;
    f->config.cpu->msr = PPC_MSR_IP;
}

static bool exi_address(u32* address) {
    if (*address >= 0x0C006800u && *address < 0x0C00683Cu)
        *address |= 0xC0000000u;
    return *address >= GCN_EXI_BASE &&
           *address < GCN_EXI_BASE + GCN_EXI_REGISTER_BYTES;
}

bool gcn_recompcore_firmware_read(GcnRecompcoreFirmware* f,
                                  u32 address, u8 size, u64* value) {
    if (!f || !value || (size != 1 && size != 2 && size != 4 && size != 8)) return false;
    if (address >= 0xFFF00000u) {
        u32 offset = address - 0xFFF00000u;
        if (f->config.hle_boot || !f->exi.rom || size > f->exi.rom_size || (u64)address + size > 0x100000000ull ||
            offset > f->exi.rom_size - size) return false;
        u64 result = 0;
        for (u8 i = 0; i < size; i++) result = (result << 8) | f->exi.rom[offset + i];
        *value = result;
        f->stats.rom_reads++;
        return true;
    }
    if (size != 4 || (address & 3u) || !exi_address(&address)) return false;
    *value = gcn_exi_bus_read(&f->exi, address, size);
    f->stats.exi_reads++;
    return true;
}

bool gcn_recompcore_firmware_write(GcnRecompcoreFirmware* f,
                                   u32 address, u8 size, u64 value, u64 core_cycles) {
    if (!f || size != 4 || (address & 3u) || !exi_address(&address)) return false;
    const GcnExiAccess access = {
        f, resolve, before_write, written, core_cycles, f->config.cpu->pc,prepare
    };
    gcn_exi_bus_write(&f->exi, &access, address, (u32)value, size);
    f->stats.exi_writes++;
    return true;
}

GcnFirmwareStats gcn_recompcore_firmware_stats(const GcnRecompcoreFirmware* f) {
    const GcnFirmwareStats empty = {0};
    return f ? f->stats : empty;
}

bool gcn_recompcore_firmware_rom(const GcnRecompcoreFirmware* f,
                                u32 offset, u32 size, const u8** bytes) {
    if (!f || !bytes || f->config.hle_boot || !f->exi.rom || size > f->exi.rom_size || offset > f->exi.rom_size - size)
        return false;
    *bytes = f->exi.rom + offset;
    return true;
}
