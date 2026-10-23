/* SPDX-License-Identifier: MIT */
#include "../src/native_services/fifo.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x) do {if (!(x)) {fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}} while (0)
static u8 received[32768];static u32 count,calls;static int reject;
static int submit(const u8* bytes,u32 size) {
    if (reject) return 0;
    if (count+size>sizeof(received)) return 0;
    memcpy(received+count,bytes,size);count+=size;calls++;return 1;
}
static void reg32(GcnCp* cp,u32 off,u32 value) {
    gcn_cp_write(cp,NULL,GCN_CP_BASE+off,value&0xFFFF,2);
    gcn_cp_write(cp,NULL,GCN_CP_BASE+off+2,value>>16,2);
}
static void setup(GcnCp* cp,u32 pointer,u32 distance) {
    gcn_cp_init(cp);reg32(cp,GCN_CP_FIFO_BASE_LO,0x1000);reg32(cp,GCN_CP_FIFO_END_LO,0x17E0);
    reg32(cp,GCN_CP_FIFO_RPTR_LO,pointer);reg32(cp,GCN_CP_FIFO_RW_DIST_LO,distance);
    gcn_cp_write(cp,NULL,GCN_CP_BASE+GCN_CP_CTRL,GCN_CP_CTRL_GPREAD_ENABLE,2);
    count=calls=0;reject=0;
}
int main(void) {
    CPUState cpu;CHECK(cpu_init(&cpu));GcnCp cp;GcnNativeFifo fifo;
    for (u32 i=0x1000;i<0x1800;i++) cpu.ram[i]=(u8)(i^i>>5);
    setup(&cp,0x17C0,128);GcnCp lle=cp;
    gcn_native_fifo_init(&fifo,&cpu,&cp,submit);
    CHECK(gcn_native_fifo_tick(&fifo,GCNLLR_FIFO_QUANTUM-1));CHECK(!calls);
    CHECK(gcn_native_fifo_tick(&fifo,1));CHECK(calls==1 && count==128);
    CHECK(!memcmp(received,cpu.ram+0x17C0,64) && !memcmp(received+64,cpu.ram+0x1000,64));
    for (int i=0;i<4;i++) gcn_cp_gpu_consume_chunk(&lle);
    CHECK(!memcmp(&cp,&lle,sizeof(cp)));
    setup(&cp,0x1000,128);reg32(&cp,GCN_CP_FIFO_BP_LO,0x1040);
    gcn_cp_write(&cp,NULL,GCN_CP_BASE+GCN_CP_CTRL,GCN_CP_CTRL_GPREAD_ENABLE|GCN_CP_CTRL_BP_ENABLE,2);
    CHECK(gcn_native_fifo_drain(&fifo));CHECK(count==64 && gcn_cp_fifo_rw_distance(&cp)==64);
    CHECK(gcn_cp_at_breakpoint(&cp));
    setup(&cp,0x1000,64);gcn_cp_write(&cp,NULL,GCN_CP_BASE+GCN_CP_CTRL,0,2);
    CHECK(gcn_native_fifo_drain(&fifo));CHECK(!calls && gcn_cp_fifo_rw_distance(&cp)==64);
    setup(&cp,0x1000,64);reject=1;CHECK(!gcn_native_fifo_drain(&fifo));
    setup(&cp,GC_MAIN_RAM_SIZE,32);CHECK(!gcn_native_fifo_drain(&fifo));CHECK(!calls);
    /* Force-drain is not limited to one scheduled batch and must terminate
     * on empty input. The synthetic wrapped stream exercises multiple batches. */
    setup(&cp,0x1000,GCNLLR_FIFO_BATCH+32);
    CHECK(gcn_native_fifo_drain(&fifo));CHECK(calls==2 && count==GCNLLR_FIFO_BATCH+32);
    CHECK(!gcn_cp_fifo_rw_distance(&cp));
    cpu_free(&cpu);return 0;
}
