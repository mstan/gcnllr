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
 * Up to two disjoint page-aligned, writable regions per process; backing storage and its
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
/* Snapshot owner: sticky writes survive ordinary epoch/cache rearming. Query
 * while all writers are parked; commit only after the complete image exists.
 * Every page is armed on commit. Errors refuse the tracked image; they never
 * authorize reusing unchecked bytes. One canonical view must cover all writers. */
bool gcn_memory_watch_snapshot_dirty(GcnMemoryWatch*,uint8_t* pages,uint32_t count);
/* Map an aligned interior watch to a logical4096-byte image whose first byte
 * precedes the watch by prefix. Unprotected edge pages are always dirty;
 * every interior image page includes all OS pages overlapping its bytes. */
bool gcn_memory_watch_snapshot_dirty_range(GcnMemoryWatch*,uint32_t prefix,uint32_t size,
    uint8_t* pages,uint32_t count);
bool gcn_memory_watch_snapshot_commit(GcnMemoryWatch*);
GcnMemoryWatchStats gcn_memory_watch_stats(const GcnMemoryWatch*);
bool gcn_memory_watch_close(GcnMemoryWatch*);

typedef struct GcnMemoryGuards GcnMemoryGuards;
typedef bool (*GcnGuardResolve)(void* user,uint32_t offset,bool writing);
/* One physical page table shared by every raw CPU view. Other clients
 * resolve actual byte observations on the machine owner before accessing
 * the unprotected backing. The page table stays alive until close. */
GcnMemoryGuards* gcn_memory_guards_open(uint8_t* const* views,uint32_t count,uint32_t size,
                                      const uint8_t* pending,GcnGuardResolve,void* user);
bool gcn_memory_guards_refresh(GcnMemoryGuards*);
/* Only for the owner publishing already-observed bytes into a view that is
 * also protected. Refresh reapplies any surviving logical ownership. */
bool gcn_memory_guards_allow_write(GcnMemoryGuards*,const uint8_t* view,uint32_t offset,uint32_t size);
bool gcn_memory_guards_close(GcnMemoryGuards*);
#ifdef __cplusplus
}
#endif
#endif
