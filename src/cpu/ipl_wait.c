/* SPDX-License-Identifier: MIT */
#include "cpu/ipl_wait.h"
#include "memory/memory.h"
#include <stdio.h>
#include <stdlib.h>

static u64 waits;
static u32 word(const u8* p) {
    return ((u32)p[0]<<24)|((u32)p[1]<<16)|((u32)p[2]<<8)|p[3];
}
static void report(void) {
    fprintf(stderr,"[native-ipl-wait] calls=%llu idle_core_cycles=%llu\n",
        (unsigned long long)waits,(unsigned long long)(waits*6144u));
}
u64 gcn_ipl_wait_count(void) {return waits;}
int gcn_ipl_wait(CPUState* cpu) {
    /* lwz r0,-0x7988(r13); cmplwi cr0,r0,0; beq loop. The IRQ handler
     * changes the event word. No successful completion is synthesized here:
     * the caller keeps its wait PC until the actual device/handler does so.
     * A 6144-cycle slice advances real devices/DEC/TB through the dispatcher,
     * bounding interrupt latency to 12.65 us, below one VI halfline.
     * Only ordinary MEM1 reads are eligible; MMIO/other code runs normally. */
    if (cpu->pc!=0x813388DCu || !(cpu->msr&0x8000u) || cpu->exception || cpu->halted)
        return 0;
    u32 available;
    const u8* code=gcn_mem_resolve(cpu,cpu->pc,&available);
    if (!code || available<12 || word(code)!=0x800D8678u ||
        word(code+4)!=0x28000000u || word(code+8)!=0x4182FFF8u) return 0;
    const u32 address=cpu->gpr[13]+(u32)(s32)(s16)0x8678u;
    if ((address&3u) || !gcn_mem_in_mem1(address,4)) return 0;
    const u8* flag=gcn_mem_resolve(cpu,address,&available);
    if (!flag || available<4 || word(flag)) return 0;
    cpu->gpr[0]=0;
    cpu->cr=(cpu->cr&0x0FFFFFFFu)|((2u|(cpu->xer>>31))<<28);
    cpu->cycles+=6144u;
    if (!waits++) atexit(report);
    return 1;
}
