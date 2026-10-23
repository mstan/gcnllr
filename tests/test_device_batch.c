/* SPDX-License-Identifier: MIT */
#include "cpu/device_batch.h"
#include <stdio.h>
#define CHECK(x) do {if (!(x)) {fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}} while (0)
typedef struct {GcnDeviceBatch* batch;u64 dsp,core,absolute,calls;int bad;} Fixture;
static void execute(void* user,u32 dsp,u32 core,u64 absolute) {
    Fixture* f=user;f->dsp+=dsp;f->core+=core;f->calls++;
    if (absolute-f->absolute!=core || !core) f->bad=1;
    f->absolute=absolute;
    gcn_device_batch_flush(f->batch); /* forced nested MMIO observation */
}
int main(void) {
    GcnDeviceBatch batch;Fixture f={.batch=&batch};gcn_device_batch_init(&batch,&f,execute);
    u64 dsp=0,core=0;
    for (u32 i=1;i<=100000;i++) {
        u32 delta=i%67+1,dd=i%11;core+=delta;dsp+=dd;
        gcn_device_batch_add(&batch,dd,delta,core,0);
        /* A dependent register read/write forces all preceding elapsed time
         * through the device graph before that observation can proceed. */
        if (i%103==0) {gcn_device_batch_flush(&batch);CHECK(f.core==core && f.dsp==dsp);}
        CHECK(batch.core<GCN_NATIVE_DEVICE_QUANTUM);
    }
    gcn_device_batch_flush(&batch);CHECK(f.core==core && f.dsp==dsp && !f.bad);
    CHECK(batch.queued==batch.flushed && batch.flushed==core && !batch.core && !batch.dsp);
    const u64 calls=f.calls;gcn_device_batch_flush(&batch);CHECK(f.calls==calls);
    gcn_device_batch_add(&batch,1024,6144,core+6144,0);CHECK(f.core==core+6144 && !f.bad);
    gcn_device_batch_add(&batch,1,6,core+6150,1);CHECK(f.core==core+6150 && batch.queued==batch.flushed);
    CHECK(batch.calls==f.calls && batch.calls<10000);
    return 0;
}
