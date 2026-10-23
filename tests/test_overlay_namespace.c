/* SPDX-License-Identifier: MIT */
#include "cpu/aot_module.h"
#include "cpu/overlay_module.h"
#include <stdio.h>

#define CHECK(x) do { if (!(x)) {fprintf(stderr,"FAIL line %d\n",__LINE__);return 1;} } while(0)
static unsigned calls;
static void body(CPUState* cpu) { ++calls; cpu->lr=cpu->pc+4; cpu->pc+=4; }
int main(void) {
    CPUState cpu;
    CHECK(cpu_init(&cpu));
    const GcnOverlayPage page={0x81200000,0x81201000,0,1};
    const GcnOverlayVariant variant={gcn_aot_fnv1a64(cpu.ram+0x1200000,4096),body};
    u32 resident=GCN_OVERLAY_UNKNOWN;
    GcnOverlayModule module={&page,&variant,&resident,1,1};
    cpu.pc=0x81200258;
    CHECK(gcn_overlay_module_call(&module,&cpu,cpu.pc));
    CHECK(calls==1 && cpu.lr==0x8120025C && cpu.pc==0x8120025C);
    cpu.pc=0x01200258;
    CHECK(!gcn_overlay_module_call(&module,&cpu,cpu.pc));
    CHECK(calls==1 && cpu.pc==0x01200258 && cpu.lr==0x8120025C);
    cpu.pc=0xC1200258;
    CHECK(!gcn_overlay_module_call(&module,&cpu,cpu.pc));
    CHECK(calls==1 && cpu.pc==0xC1200258);
    cpu.ram[0x1200258]=1;
    gcn_overlay_module_invalidate(&module,0xC1200258,4);
    cpu.pc=0x81200258;
    CHECK(!gcn_overlay_module_call(&module,&cpu,cpu.pc));
    CHECK(calls==1 && cpu.pc==0x81200258);
    cpu_free(&cpu);
    return 0;
}
