/* SPDX-License-Identifier: MIT */
#include "cpu/ipl_wait.h"
#include "cpu/interpreter.h"
#include "memory/memory.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x) do {if (!(x)) {fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}} while (0)
static void put(CPUState* cpu,u32 address,u32 value) {
    u8 bytes[4]={value>>24,value>>16,value>>8,value};
    gcn_mem_load_blob(cpu,address,bytes,4);
}
int main(void) {
    CPUState cpu;CHECK(cpu_init(&cpu));
    cpu.pc=0x813388DC;cpu.msr=0x8000;cpu.gpr[13]=0x80010000;
    cpu.cr=0xABD01234;cpu.xer=0x80000000;cpu.lr=0x813388DC;cpu.gpr[0]=0xFAFA;
    put(&cpu,cpu.pc,0x800D8678);put(&cpu,cpu.pc+4,0x28000000);put(&cpu,cpu.pc+8,0x4182FFF8);
    CPUState lle=cpu;
    CHECK(gcn_ipl_wait(&cpu));CHECK(cpu.cycles==6144);
    /* Execute the actual loop as the independent instruction oracle in this
     * component test. Product acceptance still requires zero interpreter. */
    do {CHECK(gcn_interpreter_step(&lle));} while (lle.cycles<cpu.cycles || lle.pc!=cpu.pc);
    CHECK(lle.cycles==cpu.cycles);
    CHECK(!memcmp(cpu.gpr,lle.gpr,sizeof cpu.gpr));
    CHECK(cpu.cr==lle.cr && cpu.xer==lle.xer && cpu.lr==lle.lr && cpu.pc==lle.pc);
    CPUState before=cpu;
    put(&cpu,0x80008678,1);CHECK(!gcn_ipl_wait(&cpu));CHECK(!memcmp(&cpu,&before,sizeof cpu));
    put(&cpu,0x80008678,0);
    cpu.msr=0;before=cpu;CHECK(!gcn_ipl_wait(&cpu));CHECK(!memcmp(&cpu,&before,sizeof cpu));
    cpu.msr=0x8000;put(&cpu,cpu.pc+8,0x4182FFF4);before=cpu;
    CHECK(!gcn_ipl_wait(&cpu));CHECK(!memcmp(&cpu,&before,sizeof cpu));
    cpu_free(&cpu);return 0;
}
