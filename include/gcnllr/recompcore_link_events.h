/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_RECOMPCORE_LINK_EVENTS_H
#define GCNLLR_RECOMPCORE_LINK_EVENTS_H
/* Always-on per-port Joy Bus link record (Release too), written from process
 * start and read afterwards: dumped as link-events.json beside hitches.json
 * and queried through the development debug port ("link_events").
 *
 * Bounded: GCN_LINK_EVENT_CAPACITY events per port. Every failed transfer,
 * every state transition (JoyBoot phase, RCNT Joy Bus mode, the first
 * transfer and the first success after a failure) and every NOREP latch,
 * first guest SISR observation and W1C clear is kept with full detail. Quiet
 * successes are kept in full only as the last GCN_LINK_RECENT before each
 * failure; the others are aggregated into run events of at most
 * GCN_LINK_RUN_FIELDS fields. Failure episodes (first failure to the next
 * success) are summarised separately so one missed response (an episode of
 * one failure) is told apart from a sustained removal. */
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum {
    GCN_LINK_PORTS = 4,
    GCN_LINK_EVENT_CAPACITY = 4096,
    GCN_LINK_RECENT = 8,
    GCN_LINK_RUN_FIELDS = 60,
    GCN_LINK_EPISODE_CAPACITY = 256,
    GCN_LINK_REASON_SLOTS = 16,
};
typedef enum GcnLinkEventKind {
    GCN_LINK_EVENT_TRANSFER,     /* one transaction, full detail */
    GCN_LINK_EVENT_RUN,          /* aggregated quiet successes */
    GCN_LINK_EVENT_NOREP_LATCH,  /* SI latched NOREP/COMERR on this port */
    GCN_LINK_EVENT_NOREP_READ,   /* first guest SISR read that observed the latch */
    GCN_LINK_EVENT_NOREP_CLEAR,  /* guest SISR write-1-to-clear */
    GCN_LINK_EVENT_KIND_COUNT
} GcnLinkEventKind;
/* Why a full-detail transfer was kept (bit set). */
enum {
    GCN_LINK_KEPT_FAILURE = 1u << 0,
    GCN_LINK_KEPT_CONTEXT = 1u << 1,    /* one of the last successes before a failure */
    GCN_LINK_KEPT_TRANSITION = 1u << 2, /* JoyBoot phase or RCNT mode changed */
    GCN_LINK_KEPT_RECOVERY = 1u << 3,   /* first success after a failure episode */
    GCN_LINK_KEPT_FIRST = 1u << 4,      /* first transaction on the port */
};
typedef struct GcnLinkEvent {
    uint64_t sequence;            /* per-port, 1-based, in publication order */
    uint64_t field, guest_cycle;  /* GameCube field and absolute CPU cycle */
    uint64_t gba_cycle;           /* handheld session clock */
    uint64_t gap_cycles;          /* guest cycles since the previous transfer on this port */
    uint32_t kind, kept;
    uint8_t port, command, tx, rx, result, reason, phase_before, phase_after;
    uint8_t halted, out[5], in[5], reserved;
    uint16_t rcnt_before, rcnt_after, joycnt_before, joycnt_after;
    uint16_t joystat_before, joystat_after, ie, if_reg;
    uint32_t pc, cpsr;
    /* GCN_LINK_EVENT_RUN only: transfers covered, last field/cycle and the
     * largest gap; commands counted as 0x00, 0xFF, 0x14, 0x15, other. */
    uint64_t run_count, run_last_field, run_last_cycle, run_max_gap;
    uint64_t run_commands[5];
} GcnLinkEvent;
typedef struct GcnLinkEpisode {
    uint64_t first_sequence;      /* sequence of the first failing transfer */
    uint64_t first_field, first_cycle, last_field, last_cycle;
    uint64_t end_field, end_cycle; /* first later success; 0 while open */
    uint64_t failures, norep_reads, norep_clears;
    uint32_t reasons;             /* bit per GbaHostTransferReason */
    uint8_t first_reason, first_command, phase, open;
} GcnLinkEpisode;
typedef struct GcnLinkPort {
    GcnLinkEvent events[GCN_LINK_EVENT_CAPACITY];
    uint64_t written;
    GcnLinkEvent recent[GCN_LINK_RECENT];
    uint32_t recent_count, recent_next;
    GcnLinkEvent run;
    bool run_open, have_last, norep_latched, norep_read_logged;
    uint8_t last_phase;
    uint16_t last_rcnt;
    uint64_t last_cycle;
    uint64_t transfers, failures, norep_latches, norep_reads, norep_clears;
    uint64_t failure_reasons[GCN_LINK_REASON_SLOTS];
    uint64_t consecutive_failures, longest_failure_run;
    GcnLinkEpisode episodes[GCN_LINK_EPISODE_CAPACITY];
    uint64_t episode_count;
} GcnLinkPort;
typedef struct GcnLinkEvents {
    GcnLinkPort port[GCN_LINK_PORTS];
    uint32_t ports;               /* number of wired handheld ports */
    uint64_t outside_device;       /* transactions entered outside device service */
} GcnLinkEvents;
#ifdef __cplusplus
}
#endif
#endif
