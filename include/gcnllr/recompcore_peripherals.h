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
typedef struct GcnDiscSpan { u32 offset, size; } GcnDiscSpan;
typedef struct GcnNativeDiscRead {
    GcnDiReadTiming timing;
    u64 due;
    u32 command[3],address,length;
    u8 pending;
} GcnNativeDiscRead;

/* Host-only TSTART start-to-start spacing per SI channel, by the command of
 * the previous transfer (0x14, 0x15, other): 1 us bins, last bin overflow.
 * Observation only; never part of guest state. */
enum {GCN_SI_SPACING_KINDS=3,GCN_SI_SPACING_BINS=2048};
typedef struct GcnSiSpacing {
    u64 last,starts,min[GCN_SI_SPACING_KINDS],count[GCN_SI_SPACING_KINDS];
    u8 last_command,started;
    u32 bins[GCN_SI_SPACING_KINDS][GCN_SI_SPACING_BINS];
} GcnSiSpacing;

typedef struct GcnDiscStream {
    u32 start, length, next_start, next_length, position;
    u32 playing, stop_at_end, sample, phase, queued;
    int32_t history[2][2], previous[2], pcm[16][2];
} GcnDiscStream;

typedef struct GcnNativePeripherals {
    DolDi di;
    GcnSi si;
#ifdef GCNLLR_GBA_LINK
    GcnSiDevices devices;
    /* Optional observer of NOREP latch transitions on device ports: kind is
     * GcnLinkEventKind (latch, guest SISR read that saw it, W1C clear). */
    void (*link_observer)(void* user,u32 port,u32 kind);
    void* link_observer_user;
#endif
    FILE* disc;
    struct GcnDiscPreparation* disc_preparation;
    u64 disc_size;
    u64 disc_reads, disc_bytes, disc_io_ticks, pad_transfers, pad_polls;
    GcnSiSpacing si_spacing[GCN_SI_CHANNELS];
    u64 last_disc_offset;
    u32 last_disc_size;
    u32 drive_error;
    u8 drive_state;
    bool streaming_enabled;
    GcnDiscStream stream;
    u32 cache_start,cache_size;
    u8 stream_cache[32768];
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
    GcnDiscStream stream;
    GcnNativeDiscRead read;
} GcnNativePeripheralsState;
void gcn_native_peripherals_capture(const GcnNativePeripherals*,GcnNativePeripheralsState*);
bool gcn_native_peripherals_restore(GcnNativePeripherals*,const GcnNativePeripheralsState*);
bool gcn_disc_audio(void*,u32 ticks,u32 control,u32 volume,u32 rate,bool dma,u8* bytes,u32 frames);
void gcn_native_peripherals_init(GcnNativePeripherals*);
bool gcn_native_peripherals_resident(GcnNativePeripherals*,const GcnDiscSpan*,size_t,
                                     bool (*eligible)(void*),void* user);
bool gcn_native_peripherals_mount(GcnNativePeripherals*, const char* path);
bool gcn_native_boot_read(GcnNativePeripherals*,CPUState*,u32 address,u32 offset,u32 size,bool disc_id);
void gcn_native_peripherals_close(GcnNativePeripherals*);
void gcn_native_peripherals_reset_drive(GcnNativePeripherals*,bool spinup);
bool gcn_native_peripherals_advance(GcnNativePeripherals*,CPUState*,u64 now);
u64 gcn_native_peripherals_deadline(const GcnNativePeripherals*,u64 now);
bool gcn_native_peripherals_read(GcnNativePeripherals*, u32 address, u8 size, u64* value);
bool gcn_native_peripherals_write(GcnNativePeripherals*, CPUState*, u32 address, u8 size, u64 value);
void gcn_native_peripherals_beam_poll(GcnNativePeripherals*,u32 halfline,int field);
bool gcn_native_peripherals_si_pending(const GcnNativePeripherals*);
/* SI transfer wire time (si.h): deliver the core clock, and the cycles to the
 * next transfer point for the domain owning the SI registers. */
void gcn_native_peripherals_si_advance(GcnNativePeripherals*,u64 now);
u64 gcn_native_peripherals_si_deadline(const GcnNativePeripherals*,u64 now);
void gcn_native_peripherals_si_report(const GcnNativePeripherals*,FILE*);
#ifdef __cplusplus
}
#endif
#endif
