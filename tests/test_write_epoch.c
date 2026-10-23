/* SPDX-License-Identifier: MIT */
#include "memory/write_epoch.h"
#include "memory/memory.h"
#include <stdio.h>
#include <string.h>
#include <time.h>
#define CHECK(x) do {if (!(x)) {fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}} while (0)
int main(void) {
    CPUState cpu={0};cpu.ram_size=GC_MAIN_RAM_SIZE;cpu.ram=gcn_mem1_alloc(cpu.ram_size);CHECK(cpu.ram);
    for (u32 i=0;i<cpu.ram_size;i++) CHECK(cpu.ram[i]==0);
    u64 first=0,again=0,next=0;
    /* An additional allocation takes the portable path without disturbing
     * the watched owner's epochs. It must remain zeroed and writable. */
    CPUState fallback={0};fallback.ram_size=GC_MAIN_RAM_SIZE;
    fallback.ram=gcn_mem1_alloc(fallback.ram_size);CHECK(fallback.ram);
    CHECK(fallback.ram[0]==0 && fallback.ram[GC_MAIN_RAM_SIZE-1]==0);
    CHECK(!gcn_mem_write_epoch(&fallback,0x80002000,4,&again));
    fallback.ram[0x2000]=123;CHECK(fallback.ram[0x2000]==123);
    gcn_mem1_release(fallback.ram);
#ifdef _WIN32
    CHECK(gcn_mem_write_epoch(&cpu,0x80002000,8192,&first));
    CHECK(gcn_mem_write_epoch(&cpu,0xC0002000,8192,&again) && again==first);
    /* These raw stores and memcpy model generated fast paths and block/DMA
     * writers, without calling any software dirty hook. */
    cpu.ram[0x2800]=1;
    CHECK(gcn_mem_write_epoch(&cpu,0x2000,8192,&next) && next>first);first=next;
    CHECK(gcn_mem_write_epoch(&cpu,0x80002800,1,&again) && again==first);
    memset(cpu.ram+0x2FFF,37,2);
    CHECK(gcn_mem_write_epoch(&cpu,0xC0002FFF,2,&next) && next>first);first=next;
    CHECK(gcn_mem_write_epoch(&cpu,0x80003000,4,&again) && again==first);
    mem_write32(&cpu,0x80003200,0x12345678);
    CHECK(gcn_mem_write_epoch(&cpu,0x3200,4,&next) && next>first);
    CHECK(!gcn_mem_write_epoch(&cpu,0xCC008000,4,&again));
    CHECK(!gcn_mem_write_epoch(&cpu,0x817FFFFF,2,&again));
    CHECK(!gcn_mem_write_epoch(&cpu,0x80000000,0,&again));
    CHECK(!gcn_mem_write_epoch(&cpu,0x80000000,1,NULL));
    const clock_t start=clock();
    for (unsigned i=0;i<10000;i++) CHECK(gcn_mem_write_epoch(&cpu,0x80002000,8192,&again));
    printf("10000 clean range queries: %.3f ms\n",1000.*(clock()-start)/CLOCKS_PER_SEC);
#else
    CHECK(!gcn_mem_write_epoch(&cpu,0x80002000,8192,&first));
    cpu.ram[0x2800]=1;CHECK(cpu.ram[0x2800]==1); /* portable allocation */
#endif
    gcn_mem1_release(cpu.ram);return 0;
}
