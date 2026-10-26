/* SPDX-License-Identifier: MIT */
#include "cpu/native_boundary.h"
#include "cpu/timing.h"
#include "pi/pi.h"
#include <stdio.h>
#include <string.h>
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}} while(0)
/* No DSP is installed in this fixture. The inline PI guard does not flush it;
 * retaining this register-access dependency lets us link the real PI model. */
void gcn_dsp_flush(void) {}
void gcn_dsp_flush_lazy_pi(void) {}
int main(void) {
    CPUState cpu;CHECK(cpu_init(&cpu));cpu.msr=0x8000;
    GcnNativeBoundary b={0};CHECK(!gcn_native_boundary_quiet(&b,&cpu));
    GcnPi pi;gcn_pi_init(&pi);CHECK(gcn_pi_native_boundary(&b));
    /* Only debug policy uses a fixture here. Interrupt pointers bind to the
     * actual PI/decrementer implementations, not replacement quiet flags. */
    int cosim=0,armed=0,field=0,gpr=0,lr=0;
    b.cosim=&cosim;b.checkpoint_armed=&armed;b.checkpoint_field=&field;
    b.checkpoint_gpr=&gpr;b.checkpoint_lr=&lr;
    b.decrementer_pending=ppc_native_decrementer_pending();b.bound=true;
    ppc_decrementer_reset(&cpu);CHECK(gcn_native_boundary_quiet(&b,&cpu));
    pi.reg[GCN_PI_INTMR>>2]=GCN_PI_INT_VI;
    CHECK(!gcn_native_boundary_quiet(&b,&cpu));
    const u32 cause=pi.intsr;CHECK(!gcn_native_boundary_quiet(&b,&cpu));
    CHECK(pi.intsr==cause && !cpu.exception); /* guard never acknowledges */
    gcn_pi_set_interrupt(&pi,GCN_PI_INT_VI,0);
    CHECK(gcn_native_boundary_quiet(&b,&cpu));
    cpu.spr[22]=0;ppc_decrementer_tick(&cpu,1);
    CHECK(*b.decrementer_pending && !gcn_native_boundary_quiet(&b,&cpu));
    CHECK(*b.decrementer_pending); /* no consumed decrementer */
    cpu.msr=0;CHECK(gcn_native_boundary_quiet(&b,&cpu));
    cpu.msr=0x8000;ppc_decrementer_reset(&cpu);
    armed=1;CHECK(!gcn_native_boundary_quiet(&b,&cpu));
    field=1;CHECK(gcn_native_boundary_quiet(&b,&cpu));
    gpr=1;CHECK(!gcn_native_boundary_quiet(&b,&cpu));gpr=0;
    lr=1;CHECK(!gcn_native_boundary_quiet(&b,&cpu));lr=0;
    cosim=1;CHECK(!gcn_native_boundary_quiet(&b,&cpu));cosim=0;
    cpu.exception=1;CHECK(!gcn_native_boundary_quiet(&b,&cpu));cpu.exception=0;
    cpu.halted=true;CHECK(!gcn_native_boundary_quiet(&b,&cpu));
    cpu_free(&cpu);return 0;
}
