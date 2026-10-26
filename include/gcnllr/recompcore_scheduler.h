/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_RECOMPCORE_SCHEDULER_H
#define GCNLLR_RECOMPCORE_SCHEDULER_H
#include <stdbool.h>
#include <stdint.h>

/* Owner-thread service for one cooperating device group. Device time is the
 * monotonic cycle_domain clock, never the guest-writable timebase. Selection
 * is fixed at initialization by the host build; there is no policy switch.
 * Callbacks and user storage must outlive this object. No heap/OS/GPU state. */
typedef enum GcnNativeSchedulerMode {
    GCN_NATIVE_SCHEDULER_IMMEDIATE = 0,
    GCN_NATIVE_SCHEDULER_LAGGED = 1
} GcnNativeSchedulerMode;
typedef bool (*GcnNativeSchedulerAdvance)(void* user,uint64_t elapsed);
/* Pure relative distance measured at the committed device cursor. Return
 * UINT64_MAX for no scheduled event. Every CPU-visible event must be included.
 * An already due event returns zero or one, never UINT64_MAX. */
typedef uint64_t (*GcnNativeSchedulerDeadline)(void* user,uint64_t cursor);
typedef struct GcnNativeScheduler {
    uint64_t cursor,credits,services,deferred,failures;
    GcnNativeSchedulerAdvance advance;
    GcnNativeSchedulerDeadline deadline;
    void* user;
    GcnNativeSchedulerMode mode;
    bool failed,servicing;
} GcnNativeScheduler;
bool gcn_native_scheduler_init(GcnNativeScheduler*,GcnNativeSchedulerMode,uint64_t now,
    GcnNativeSchedulerAdvance,GcnNativeSchedulerDeadline,void* user);
/* Called after the cycle domain credits only the executed prefix. Immediate
 * mode preserves the old per-credit service. Lagged mode still services every
 * due event before returning, including from an SPR observation. */
bool gcn_native_scheduler_credit(GcnNativeScheduler*,uint64_t now);
/* Required before ordinary MMIO and at end-turn before IRQ delivery/debug.
 * A failed or reentrant callback makes the service terminal; never retry a
 * partially advanced device group or report successful synchronization. */
bool gcn_native_scheduler_barrier(GcnNativeScheduler*,uint64_t now);
/* Pure owner-thread query. Corrects device-relative distance for pending lag;
 * returns one on failure, a backwards clock or an already reached deadline. */
uint64_t gcn_native_scheduler_deadline(const GcnNativeScheduler*,uint64_t now);
const char* gcn_native_scheduler_identity(const GcnNativeScheduler*);
#endif
