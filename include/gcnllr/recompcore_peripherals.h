/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef GCNLLR_RECOMPCORE_PERIPHERALS_H
#define GCNLLR_RECOMPCORE_PERIPHERALS_H
#include "gxruntime/di.h"
#include "si/si.h"
#include <gc_wii/di_read_timing.h>
#include <stddef.h>
#include <stdio.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct GcnNativeDiscRead {
    GcnDiReadTiming timing;
    u64 due;
    u32 command[3],address,length;
    u8 pending;
} GcnNativeDiscRead;

typedef struct GcnNativePeripherals {
    DolDi di;
    GcnSi si;
#ifdef GCNLLR_GBA_LINK
    GcnSiDevices devices;
#endif
    FILE* disc;
    struct GcnDiscPreparation* disc_preparation;
    u64 disc_size;
    u64 disc_reads, disc_bytes, disc_io_ticks, pad_transfers, pad_polls;
    u64 last_disc_offset;
    u32 last_disc_size;
    u32 drive_error;
    u8 drive_state;
    bool streaming_enabled;
    GcnNativeDiscRead read;
    void* written_user;
    void (*written)(void*,u32 address,u32 size);
    bool (*writing)(void*,u32 address,u32 size);
} GcnNativePeripherals;
/* Build-specific values. The mount and callbacks are owned by the machine.
 * Every DI transfer names its offset, so the host file cursor is derived. */
typedef struct GcnNativePeripheralsState {
    u8 di[offsetof(DolDi,execute)];
    u8 si[offsetof(GcnSi,irq)];
    GcnSiPadInput input[GCN_SI_CHANNELS];
    u32 next_poll_halfline,drive_error;
    u64 disc_size;
    u8 drive_state,streaming_enabled,disc_present;
    GcnNativeDiscRead read;
} GcnNativePeripheralsState;
void gcn_native_peripherals_capture(const GcnNativePeripherals*,GcnNativePeripheralsState*);
bool gcn_native_peripherals_restore(GcnNativePeripherals*,const GcnNativePeripheralsState*);
void gcn_native_peripherals_init(GcnNativePeripherals*);
bool gcn_native_peripherals_mount(GcnNativePeripherals*, const char* path);
void gcn_native_peripherals_close(GcnNativePeripherals*);
void gcn_native_peripherals_reset_drive(GcnNativePeripherals*,bool spinup);
bool gcn_native_peripherals_advance(GcnNativePeripherals*,CPUState*,u64 now);
u64 gcn_native_peripherals_deadline(const GcnNativePeripherals*,u64 now);
bool gcn_native_peripherals_read(GcnNativePeripherals*, u32 address, u8 size, u64* value);
bool gcn_native_peripherals_write(GcnNativePeripherals*, CPUState*, u32 address, u8 size, u64 value);
void gcn_native_peripherals_beam_poll(GcnNativePeripherals*,u32 halfline,int field);
bool gcn_native_peripherals_si_pending(const GcnNativePeripherals*);
#ifdef __cplusplus
}
#endif
#endif
