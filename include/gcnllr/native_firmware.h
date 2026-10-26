/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_NATIVE_FIRMWARE_H
#define GCNLLR_NATIVE_FIRMWARE_H
#include "core/cpu.h"
#include "gcnllr/recompcore_firmware.h"
#ifdef __cplusplus
extern "C" {
#endif
u32 gcn_firmware_crc32(const u8* bytes, u32 size);
bool gcn_native_firmware_identity(const GcnRecompcoreFirmware* firmware);
int gcn_native_firmware_dispatch(CPUState* cpu);
const char* gcn_native_firmware_ipl_hash(void);
#ifdef __cplusplus
}
#endif
#endif
