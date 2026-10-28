/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_FIRMWARE_SERVICES_H
#define GCNLLR_FIRMWARE_SERVICES_H
#include "core/cpu.h"
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Optional BIOS caller services. Original static bodies remain the fallback.
 * The caller must be an uncharged block entry. Strict timing admits only
 * operations fitting the current CPU/device deadline. Experimental bounded
 * HLE timing owns one short operation across an interior event; all actual
 * cycles retire and due events run on return. Selection/callbacks stay fixed
 * at build/boot; the strict provider and original AOT bodies remain available. */
typedef bool (*GcnFirmwareWrite)(void*,CPUState*,u32,u32);
typedef bool (*GcnFirmwareFifo)(void*,CPUState*,const u8*,u32);
/* A rejected write is terminal and latches failed(). A FIFO callback may
 * decline the byte-batch optimization before effects, allowing ordinary bus
 * writes. The owner must propagate any partial/terminal FIFO error itself. */
typedef struct {
    void* user;
    GcnFirmwareWrite writing;
    GcnFirmwareFifo fifo;
    /* Optional whole-call native writer: prepare before sized stores;
     * commit merged written ranges before FIFO/bus observations and return.
     * Journals/reservations remain at each actual store. No guest execution
     * or foreign-thread access may intervene inside this owner-thread call. */
    GcnFirmwareWrite prepare;
    GcnFirmwareWrite commit;
} GcnFirmwareServices;
void gcn_firmware_services_bind(const GcnFirmwareServices*);
bool gcn_firmware_services_call(CPUState*,u32);
bool gcn_firmware_services_failed(void);
bool gcn_firmware_services_ready(void);
/* Whole-function replay requires its bound byte sink; refusal is terminal. */
bool gcn_ipl_replay_fifo(CPUState*,const u8*,u32);
bool gcn_ipl_flush_writes(CPUState*);
bool gcn_firmware_native_gx_call(CPUState*,u32);
bool gcn_firmware_native_gx_entry(u32);
uint64_t gcn_firmware_services_calls(void);
/* Optional build-selected service group in the fixed CPU/MEM1 module.
 * Only external memory/publication/FIFO effects cross into the board owner.
 * The main firmware API separately verifies CPU/IPL/storage identity. */
enum { GCN_FIRMWARE_SERVICES_ABI=1 };
typedef struct {
    u32 abi,size;
    void (*bind)(const GcnFirmwareServices*);
    bool (*call)(CPUState*,u32);
    uint64_t (*calls)(void);
    bool (*failed)(void);
} GcnFirmwareServicesApi;
typedef const GcnFirmwareServicesApi* (*GcnGetFirmwareServicesApi)(void);
#ifdef __cplusplus
}
#endif
#endif
