/* SPDX-License-Identifier: MIT */
#include "fifo.h"
#include <string.h>
void gcn_native_fifo_init(GcnNativeFifo* fifo,CPUState* cpu,GcnCp* cp,GcnNativeFifoSubmit submit) {
    memset(fifo,0,sizeof(*fifo));fifo->cpu=cpu;fifo->cp=cp;fifo->submit=submit;
}
static int batch(GcnNativeFifo* fifo) {
    u32 size=0;
    while (size<sizeof(fifo->bytes) && fifo->cp->gp_read_enable &&
           gcn_cp_fifo_rw_distance(fifo->cp)>=GCN_CP_GATHER_PIPE_SIZE && !gcn_cp_at_breakpoint(fifo->cp)) {
        const u32 offset=gcn_cp_fifo_read_pointer(fifo->cp)&0x1FFFFFFFu;
        if (offset>fifo->cpu->ram_size || GCN_CP_GATHER_PIPE_SIZE>fifo->cpu->ram_size-offset)
            return -1;
        memcpy(fifo->bytes+size,fifo->cpu->ram+offset,GCN_CP_GATHER_PIPE_SIZE);
        gcn_cp_gpu_consume_chunk(fifo->cp);size+=GCN_CP_GATHER_PIPE_SIZE;
    }
    if (size && !fifo->submit(fifo->bytes,size)) return -1;
    return (int)size;
}
int gcn_native_fifo_tick(GcnNativeFifo* fifo,u32 cycles) {
    if (!fifo->cpu || !fifo->cp || !fifo->cp->gp_read_enable) {fifo->elapsed=0;return 1;}
    fifo->elapsed+=cycles;
    if (fifo->elapsed<GCNLLR_FIFO_QUANTUM) return 1;
    fifo->elapsed%=GCNLLR_FIFO_QUANTUM;
    return batch(fifo)>=0;
}
int gcn_native_fifo_drain(GcnNativeFifo* fifo) {
    if (!fifo->cpu || !fifo->cp) return 1;
    fifo->elapsed=0;
    int consumed;
    do {consumed=batch(fifo);} while (consumed>0);
    return consumed>=0;
}
