/* SPDX-License-Identifier: MIT */
#include "cpu/device_batch.h"
#include <string.h>
void gcn_device_batch_init(GcnDeviceBatch* batch,void* user,GcnDeviceBatchFn execute) {
    memset(batch,0,sizeof(*batch));batch->user=user;batch->execute=execute;
}
void gcn_device_batch_flush(GcnDeviceBatch* batch) {
    if (!batch->core) return;
    const u32 dsp=batch->dsp,core=batch->core;const u64 absolute=batch->absolute;
    /* Clear before executing: MMIO reached by a callback can request a
     * nested observation without retiring the same elapsed time twice. */
    batch->dsp=batch->core=0;batch->flushed+=core;batch->calls++;
    batch->execute(batch->user,dsp,core,absolute);
}
void gcn_device_batch_add(GcnDeviceBatch* batch,u32 dsp,u32 core,u64 absolute,int force) {
    batch->dsp+=dsp;batch->core+=core;batch->absolute=absolute;batch->queued+=core;
    if (batch->core>=GCN_NATIVE_DEVICE_QUANTUM || force) gcn_device_batch_flush(batch);
}
