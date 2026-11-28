/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_NATIVE_FIBER_H
#define GCNLLR_NATIVE_FIBER_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct GcnNativeFibers GcnNativeFibers;
typedef struct GcnNativeFiber GcnNativeFiber;
typedef struct GcnNativeFiberCheckpoint GcnNativeFiberCheckpoint;
typedef void (*GcnNativeFiberEntry)(void*);

/* The opening thread is the root. Only the running fiber can call in. A
 * completed entry returns control to root. Close from the root. On the
 * thread backend, closing wakes suspended entries so they can unwind. */
GcnNativeFibers* gcn_native_fibers_open(void);
/* Explicit continuation ownership for same-process rollback. Supported on
 * Windows x64 and Linux ucontext; other hosts retain the ordinary fiber path.
 * Capture/restore/close checkpoints on the root only, with guest fibers parked.
 * Caller-owned user/entry data must be checkpointed and retained separately.
 * Checkpoints are tied to this set, its stack addresses and the running build;
 * they are not portable files or cross-process execution snapshots. */
bool gcn_native_fibers_checkpoint_supported(void);
GcnNativeFibers* gcn_native_fibers_open_checkpointable(void);
GcnNativeFiberCheckpoint* gcn_native_fibers_capture(GcnNativeFibers*);
bool gcn_native_fibers_restore(GcnNativeFibers*, const GcnNativeFiberCheckpoint*);
void gcn_native_fibers_checkpoint_close(GcnNativeFiberCheckpoint*);
GcnNativeFiber* gcn_native_fibers_root(GcnNativeFibers*);
GcnNativeFiber* gcn_native_fibers_current(GcnNativeFibers*);
GcnNativeFiber* gcn_native_fiber_create(GcnNativeFibers*, GcnNativeFiberEntry, void*);
bool gcn_native_fiber_switch_to(GcnNativeFibers*, GcnNativeFiber*);
/* Discard a suspended fiber whose guest thread has already exited. */
bool gcn_native_fiber_discard(GcnNativeFibers*, GcnNativeFiber*);
void gcn_native_fibers_close(GcnNativeFibers*);

#ifdef __cplusplus
}
#endif
#endif
