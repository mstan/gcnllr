/* SPDX-License-Identifier: MIT */
#include "cpu/fifo_submit.h"
#include "debug/rings.h"
#include "trace/trace.h"
#include <stdio.h>
#include <stdlib.h>
static CPUState* owner;
static GcnFifoWriter writer;
static void* user;
static PPCExternalWrite bus_write;
static void* bus_user;
static u64 calls,bytes_submitted;
static void report(void) {
    fprintf(stderr,"[native-fifo-submit] calls=%llu bytes=%llu\n",
        (unsigned long long)calls,(unsigned long long)bytes_submitted);
}
void gcn_fifo_set_writer(CPUState* cpu,GcnFifoWriter callback,void* data) {
    owner=cpu;writer=callback;user=data;
    bus_write=cpu ? cpu->external_write:NULL;
    bus_user=cpu ? cpu->external_user_data:NULL;
}
int gcn_fifo_try_submit(CPUState* cpu,const u8* bytes,u32 size) {
    if(!cpu || cpu!=owner || !writer || !bytes || !size ||
       cpu->external_write!=bus_write || cpu->external_user_data!=bus_user ||
       gcn_ring_history_enabled() || gcn_trace_active()) return 0;
    if(!writer(user,cpu,bytes,size)) return 0;
    if(!calls++) atexit(report);
    bytes_submitted+=size;return 1;
}
