/* SPDX-License-Identifier: MIT
 * Development-only machine rings. Only GCNLLR_DEVELOPMENT builds create or
 * fill them; they record from start with nothing to arm and are read through
 * the development query path. Player builds contain no storage or recording.
 */
#ifndef GCNLLR_RECOMPCORE_DEV_RINGS_H
#define GCNLLR_RECOMPCORE_DEV_RINGS_H
#include <stdint.h>
#include "gcnllr/recompcore_frame_cost.h"

/* Monotonic machine counters. The ring stores the difference per present. */
typedef struct GcnDevCounters {
    uint64_t native_instructions, interpreted_instructions;
    uint64_t dispatches, native_dispatches, misses;
    uint64_t function_services, scheduler_services, scheduler_credits;
    uint64_t enters, frame_slot_waits, timebase_waits, exceptions;
    uint64_t clock_commits[8];
    uint64_t frame_wait[GCN_FRAME_WAIT_OUTCOME_COUNT];
    /* Native call-return continuation entries, native restarts of a fiber at
     * a new guest PC, and FP-unavailable exceptions delivered natively. */
    uint64_t continuations, restarts, fp_deliveries;
} GcnDevCounters;

typedef struct GcnDevCounterSample {
    uint64_t field;
    GcnDevCounters delta;
} GcnDevCounterSample;

typedef struct GcnDevCounterRing {
    GcnDevCounterSample samples[GCN_FRAME_COST_CAPACITY];
    GcnDevCounters cursor;
    uint64_t last_field;
} GcnDevCounterRing;

/* How an architectural exception reached its vector. */
typedef enum GcnExceptionPath {
    GCN_EXCEPTION_NATIVE_DELIVERY,  /* native interrupt delivery into the compiled handler */
    GCN_EXCEPTION_RI_FALLBACK,      /* RI clear or vector mismatch: interpreter continues */
    GCN_EXCEPTION_NATIVE_FALLBACK,  /* raised by native code, continued on the interpreter */
    GCN_EXCEPTION_INTERPRETER,      /* raised or delivered by the machine loop/interpreter */
    GCN_EXCEPTION_SYSTEM_CALL,      /* native cache-synchronization system call */
    GCN_EXCEPTION_PATH_COUNT
} GcnExceptionPath;

enum {
    GCN_DEV_ENTRY_HISTORY = 16,
    GCN_EXCEPTION_RING = 1024,
    GCN_EXCEPTION_RARE_RING = 256,
    GCN_EXCEPTION_VECTORS = 32, /* vector offset >> 8 */
    GCN_MISS_TABLE = 1024,
};

typedef struct GcnExceptionEvent {
    uint64_t serial, cycles, field;
    uint32_t vector, pc, srr0, srr1, msr, r1, r3, lr, thread, context, exception;
    uint32_t path, entry_count;
    uint32_t entries[GCN_DEV_ENTRY_HISTORY]; /* oldest first */
} GcnExceptionEvent;

/* External, decrementer and system-call entries are routine; every other
 * vector is also kept in the rare ring so interrupt traffic cannot evict it. */
typedef struct GcnExceptionRing {
    GcnExceptionEvent all[GCN_EXCEPTION_RING];
    GcnExceptionEvent rare[GCN_EXCEPTION_RARE_RING];
    uint64_t count, rare_count;
    uint64_t by_vector[GCN_EXCEPTION_VECTORS][GCN_EXCEPTION_PATH_COUNT];
} GcnExceptionRing;

/* Native-to-interpreter transitions keyed by site/target/reason, with the
 * interpreted instructions each one caused before native code resumed. */
typedef struct GcnMissSite {
    uint32_t site, target, reason, used;
    uint64_t events, instructions;
} GcnMissSite;

typedef struct GcnMissTable {
    GcnMissSite slots[GCN_MISS_TABLE];
    uint64_t overflow_events, overflow_instructions, used;
} GcnMissTable;

typedef struct GcnDevRings {
    const GcnDevCounterRing* counters;
    const GcnExceptionRing* exceptions;
    const GcnMissTable* misses;
    /* 0 when native bodies keep no per-instruction count (native_instruction_state
     * off): counters then carry no native_instructions value. */
    int native_instructions_collected;
} GcnDevRings;
#endif
