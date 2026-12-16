/* SPDX-License-Identifier: MIT */
#include "gcnllr/native_firmware.h"
#if !GCNLLR_HLE_BOOT
#if !GCNLLR_FIRMWARE_CPU_MODULE
#include "generated.h"
#endif
#include "firmware_identity.h"
#endif

u32 gcn_firmware_crc32(const u8* bytes, u32 size) {
    u32 crc = 0xFFFFFFFFu;
    for (u32 i = 0; i < size; i++) {
        crc ^= bytes[i];
        for (u32 b = 0; b < 8; b++) crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
    }
    return ~crc;
}

#if !GCNLLR_HLE_BOOT
bool gcn_native_firmware_identity(const GcnRecompcoreFirmware* firmware) {
    const u8* bytes;
    return gcn_recompcore_firmware_rom(firmware, 0x100, 0x700, &bytes) &&
           gcn_firmware_crc32(bytes, 0x700) == GCN_FIRMWARE_BS1_CRC32;
}

int gcn_native_firmware_dispatch(CPUState* cpu) {
#if GCNLLR_FIRMWARE_CPU_MODULE
    /* This build requires the selected module. A miss must reach the owner's
     * terminal native-miss path; it must not silently select another CPU. */
    (void)cpu;return 0;
#else
    /* The capture used as compiler input spans the later apploader arena,
     * but those pre-load bytes are not its executable image. Its real disc
     * payload needs its own verified native module; never execute the stale
     * firmware candidate there after DI has replaced it. */
    if(cpu->pc>=0x81200000u && cpu->pc<0x81300000u)return 0;
    /* The donor dispatch includes physical MEM1 aliases. Real exceptions
     * enter physical low-memory vectors; raw original-only lookup would miss
     * those despite the installed vector having a compiled cached alias. */
    return dolrecomp_call(cpu, cpu->pc);
#endif
}

const char* gcn_native_firmware_ipl_hash(void) {
    return GCN_FIRMWARE_IPL_SHA256;
}
#else
/* This build links no IPL CPU dispatch. Session identity must distinguish
 * its initialization contract from every original firmware revision. */
const char* gcn_native_firmware_ipl_hash(void) { return "hle-disc-v2"; }
#endif
