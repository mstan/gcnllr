/* SPDX-License-Identifier: MIT */
#include "cpu/cpu.h"
#include "cpu/interpreter.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"line %d: %s\n",__LINE__,#x); return 1; } } while(0)
extern void func_10000000_fixture(CPUState*);
static void put(CPUState* cpu, u32 address, u32 value) {
    u8* p = cpu->ram + address - GC_RAM_BASE;
    p[0] = value >> 24; p[1] = value >> 16; p[2] = value >> 8; p[3] = value;
}
static void setup(CPUState* cpu, u32 base, u32 immediate) {
    memset(cpu->gpr,0,sizeof(cpu->gpr)); memset(cpu->fpr,0,sizeof(cpu->fpr));
    memset(cpu->ps1,0,sizeof(cpu->ps1)); memset(cpu->ram+0x1230000,0,32);
    cpu->cycles=0; cpu->exception=cpu->srr0=cpu->srr1=cpu->cr=cpu->xer=cpu->fpscr=cpu->lr=0;
    const u32 words[] = {0x3C608123u, 0x3863FFF0u, 0x38800000u | immediate,
        0x90830010u, 0x80A30010u, 0xC0230014u, 0xD0230018u,
        0x34C4FF80u, 0x48001001u, 0x48000102u};
    for (u32 i=0;i<10;i++) put(cpu,base+i*4u,words[i]);
    put(cpu,0x81230004u,0x3FA00000u); /* 1.25f */
    cpu->pc=base; cpu->msr=0x2000u; cpu->cycle_deadline=1000000;
    cpu->native_pc_bias=base-0x10000000u;
}
static int same(CPUState* a, CPUState* b) {
    if (a->pc!=b->pc || a->cycles!=b->cycles || a->cr!=b->cr || a->xer!=b->xer)
        fprintf(stderr,"native pc=%08X cycles=%llu cr=%08X xer=%08X; reference pc=%08X cycles=%llu cr=%08X xer=%08X\n",
          a->pc,(unsigned long long)a->cycles,a->cr,a->xer,b->pc,(unsigned long long)b->cycles,b->cr,b->xer);
    for (int i=0;i<32;i++) if (a->gpr[i]!=b->gpr[i])
        fprintf(stderr,"gpr[%d] native=%08X reference=%08X\n",i,a->gpr[i],b->gpr[i]);
    return !memcmp(a->gpr,b->gpr,sizeof(a->gpr)) && !memcmp(a->fpr,b->fpr,sizeof(a->fpr)) &&
        a->pc==b->pc && a->lr==b->lr && a->cr==b->cr && a->xer==b->xer &&
        a->fpscr==b->fpscr && a->srr0==b->srr0 && a->srr1==b->srr1 &&
        a->cycles==b->cycles && a->exception==b->exception &&
        !memcmp(a->ram+0x1230000,b->ram+0x1230000,32);
}
int main(void) {
    CPUState native,reference;
    CHECK(cpu_init(&native));
    /* The host's locked-cache device is a singleton. This fixture exercises
     * ordinary MEM1 only, so its ISA oracle needs only a separate flat image. */
    reference=native;
    reference.ram=calloc(1,native.ram_size);
    CHECK(reference.ram);
    for (u32 placement=0;placement<2;placement++) {
        u32 base=0x80009000u+placement*0x10000u;
        setup(&native,base,127u+placement); setup(&reference,base,127u+placement);
        func_10000000_fixture(&native);
        for (u32 i=0;i<9;i++) CHECK(gcn_interpreter_step(&reference));
        CHECK(same(&native,&reference));
        CHECK(native.pc==base+0x1020u && native.lr==base+36u);
        native.pc=reference.pc=base+36u;
        func_10000000_fixture(&native); CHECK(gcn_interpreter_step(&reference));
        CHECK(same(&native,&reference)); CHECK(native.pc==0x100u);
        /* Lazy-FPU exception CIA must be the actual relocated instruction. */
        native.pc=reference.pc=base+20u; native.msr=reference.msr=0;
        func_10000000_fixture(&native); CHECK(gcn_interpreter_step(&reference));
        CHECK(same(&native,&reference)); CHECK(native.srr0==base+20u);
    }
    cpu_free(&native); free(reference.ram);
    return 0;
}
