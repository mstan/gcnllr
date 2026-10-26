/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef GCNLLR_RECOMPCORE_PERIPHERALS_H
#define GCNLLR_RECOMPCORE_PERIPHERALS_H
#include "gxruntime/di.h"
#include "si/si.h"
#include "gxruntime/headless_backend.h"
#include <stdio.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct GcnNativePeripherals {
    DolDi di;
    GcnSi si;
    DolPadState pads[4];
    FILE* disc;
    u64 disc_size;
    u64 disc_reads, disc_bytes, pad_transfers, pad_polls;
    u32 drive_error;
    u8 drive_state;
    bool streaming_enabled;
    bool pad_connected[4];
    void* written_user;
    void (*written)(void*,u32 address,u32 size);
    bool (*writing)(void*,u32 address,u32 size);
} GcnNativePeripherals;
void gcn_native_peripherals_init(GcnNativePeripherals*);
bool gcn_native_peripherals_mount(GcnNativePeripherals*, const char* path);
void gcn_native_peripherals_close(GcnNativePeripherals*);
void gcn_native_peripherals_reset_drive(GcnNativePeripherals*,bool spinup);
bool gcn_native_peripherals_read(GcnNativePeripherals*, u32 address, u8 size, u64* value);
bool gcn_native_peripherals_write(GcnNativePeripherals*, CPUState*, u32 address, u8 size, u64 value);
void gcn_native_peripherals_beam_poll(GcnNativePeripherals*,u32 halfline,int field);
bool gcn_native_peripherals_si_pending(const GcnNativePeripherals*);
#ifdef __cplusplus
}
#endif
#endif
