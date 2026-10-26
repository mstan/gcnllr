/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_MEMORY_WATCH_H
#define GCNLLR_MEMORY_WATCH_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct GcnMemoryWatch GcnMemoryWatch;
/* Read-only owner-thread generation identity. Queries arm watched ranges;
 * every raw/native or prepared write changes generation before the store.
 * Callers may cache only after arming ALL bytes on which the result depends.
 * No concurrent writer may run during validation/query/cache publication.
 * Pointers outlive the view until successful close. Disabled means no cache
 * permission, even if a saved generation happens to compare equal. */
typedef struct GcnMemoryWatchClock {
    const volatile int64_t* generation;
    const volatile long* disabled;
} GcnMemoryWatchClock;
typedef struct {
    uint64_t queries,write_faults,rearms;
    uint32_t watched_pages,disabled;
} GcnMemoryWatchStats;
/* Optional host optimization. A NULL watcher/false epoch means compare actual
 * bytes. The portable implementation always supplies that functioning path.
 * One page-aligned, writable MEM1 region per process; backing storage and its
 * protection must remain owned by the caller until close succeeds.
 * Queries run at boundaries without concurrent writers. Native CPU kernels
 * may write in parallel between those boundaries. No guest code is changed. */
bool gcn_memory_watch_available(void);
bool gcn_memory_watch_clock(GcnMemoryWatch*,GcnMemoryWatchClock*);
GcnMemoryWatch* gcn_memory_watch_open(void* memory,uint32_t size);
bool gcn_memory_watch_epoch(GcnMemoryWatch*,uint32_t offset,uint32_t size,uint64_t* epoch);
/* OS file/device APIs can reject writes to protected user buffers instead of
 * delivering a user-mode fault. Notify before passing MEM1 to such an API.
 * CPU-side stores/memcpy need no notification. No queries run during the write. */
bool gcn_memory_watch_prepare_write(GcnMemoryWatch*,uint32_t offset,uint32_t size);
GcnMemoryWatchStats gcn_memory_watch_stats(const GcnMemoryWatch*);
bool gcn_memory_watch_close(GcnMemoryWatch*);
#ifdef __cplusplus
}
#endif
#endif
