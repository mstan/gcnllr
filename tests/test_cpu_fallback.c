/* SPDX-License-Identifier: MIT */
#include "cpu/dispatch_step.h"
#include "memory/memory.h"
#include <stdio.h>
#define CHECK(x) do {if (!(x)) {fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}} while(0)
static unsigned native_calls;
static int native_failure;
static int native(CPUState* cpu) {
    native_calls++;
    if (native_failure) {
        cpu->halted=true;cpu->halt_reason=GCN_HALT_EXCEPTION;
        return native_failure==1;
    }
    if (cpu->pc!=0x80001000 && cpu->pc!=0x80001008) return 0;
    cpu->gpr[3]+=10;cpu->pc+=4;cpu->cycles++;return 1;
}
int main(void) {
    CPUState cpu;CHECK(cpu_init(&cpu));
    gcn_interpreter_capture_begin();
    cpu.pc=0x80001000;
    /* One deliberately absent native instruction, between two native entries. */
    mem_write32(&cpu,0x80001004,0x38630001,cpu.pc); /* addi r3,r3,1 */
    int failure=0;
    CHECK(gcn_cpu_dispatch_step(&cpu,false,native,&failure));
    CHECK(cpu.gpr[3]==10 && cpu.pc==0x80001004 && native_calls==1);
#ifdef GCNLLR_STATIC_CPU
    CHECK(!gcn_cpu_dispatch_step(&cpu,false,native,&failure));
    CHECK(failure && cpu.pc==0x80001004 && cpu.gpr[3]==10);
    CHECK(gcn_interpreter_instruction_count()==0);
#else
    CHECK(gcn_cpu_dispatch_step(&cpu,false,native,&failure));
    CHECK(cpu.gpr[3]==11 && cpu.pc==0x80001008 && !failure);
    CHECK(gcn_cpu_dispatch_step(&cpu,false,native,&failure));
    CHECK(cpu.gpr[3]==21 && cpu.pc==0x8000100C && native_calls==3);
    /* Same miss twice: two retired instructions, one content identity. */
    cpu.pc=0x80001004;
    CHECK(gcn_cpu_dispatch_step(&cpu,false,native,&failure));
    CHECK(cpu.gpr[3]==22 && gcn_interpreter_instruction_count()==2);
    /* Reused PC with changed code must be captured as a new identity. */
    mem_write32(&cpu,0x80001004,0x38630002,cpu.pc);
    cpu.pc=0x80001004;
    CHECK(gcn_cpu_dispatch_step(&cpu,false,native,&failure));
    CHECK(cpu.gpr[3]==24 && gcn_interpreter_unique_miss_count()==2);
    CHECK(gcn_interpreter_instruction_count()==3);
#endif
    CHECK(gcn_interpreter_unique_miss_count()==
#ifdef GCNLLR_STATIC_CPU
        1
#else
        2
#endif
    );
    /* A device error is terminal even when its native entry claims success
     * or declines. Never reclassify that failure as missing CPU coverage or
     * run an interpreter instruction to get past it. */
    const u64 retired=gcn_interpreter_instruction_count();
    const u64 misses=gcn_interpreter_unique_miss_count();
    for (int kind=1;kind<=2;kind++) {
        cpu.pc=0x80001000;cpu.halted=false;native_failure=kind;failure=0;
        CHECK(!gcn_cpu_dispatch_step(&cpu,false,native,&failure));
        CHECK(cpu.halted && failure && gcn_interpreter_instruction_count()==retired);
        CHECK(gcn_interpreter_unique_miss_count()==misses);
    }
    const unsigned calls_before=native_calls;
    CHECK(!gcn_cpu_dispatch_step(&cpu,false,native,&failure));
    CHECK(native_calls==calls_before); /* already terminal: no more execution */
    gcn_interpreter_shutdown();cpu_free(&cpu);return 0;
}
