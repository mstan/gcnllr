/* SPDX-License-Identifier: MIT */
#include "cpu/cpu.h"
#include "backend/native_function_abi.h"
#include <setjmp.h>
#include <stdio.h>
#define GCNLLR_QA_STOP_ON_MISS 0
enum {NATIVE_TIME_SERVICE};
typedef struct {
    CPUState* cpu;
    DrNativeCpu function_cpu;
    u64 native_misses,unsupported_instructions,function_work;
    struct {u64 absolute_cycles;} clock;
    bool function_fallback_requested;
    uint32_t ui_view_depth,copy_view_depth;
} GcnNativeMachine;
static jmp_buf leaving;
static unsigned view_resets;
static void function_ui_view(DrNativeCpu* native,float scale,float anchor){(void)native;(void)scale;(void)anchor;++view_resets;}
static void function_copy_view(DrNativeCpu* native,float ax,float bx){(void)native;(void)ax;(void)bx;++view_resets;}
static _Noreturn void function_restart(DrNativeCpu* native,u32 site,u32 target){(void)native;(void)site;(void)target;longjmp(leaving,2);}
static _Noreturn void function_leave(GcnNativeMachine* m){(void)m;longjmp(leaving,1);}
static void function_clock_commit(GcnNativeMachine* m,int origin) {
    (void)origin;
    m->clock.absolute_cycles+=m->function_cpu.work-m->function_work;
    m->function_work=m->function_cpu.work;
}
#define GCN_DEV(statement) do { } while(0)
static unsigned interpreted_entries;
static void interpreter_entered(GcnNativeMachine* m,u32 site,u32 target,u32 reason) {
    (void)m;(void)site;(void)reason;
    if(target==0x00000700u)++interpreted_entries; /* the program vector */
}
/* These are the production continuation/preservation functions, not copies. */
#include "../src/recompcore/function_continuation.inc"
#include "../src/recompcore/function_floating.inc"
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main(void) {
    static CPUState cpu;
    static GcnNativeMachine machine;
    static u32 r[32],cr=0x12345678,lr=0x80001234,ctr=9,xer=0x20000000,fpscr=3;
    static DrNativeFloat f[32];static u64 work=17;
    for(unsigned i=0;i<32;++i){r[i]=0x1000u+i;f[i]=(DrNativeFloat){{i+0.25,-(double)i-0.5}};}
    machine.cpu=&cpu;machine.clock.absolute_cycles=100;
    DrNativeFrame frame={.gpr=r,.fpr=f,.cr=&cr,.lr=&lr,.ctr=&ctr,.xer=&xer,.fpscr=&fpscr,
        .work=&work,.gpr_mask=UINT32_MAX,.fpr_mask=UINT32_MAX,.remaining_cycles=5};
    machine.function_cpu=(DrNativeCpu){.host=&machine,.frame=&frame,.instructions=5,.instruction_pc=0x80005008};
    /* A real architectural helper raises the invalid-TBR program exception.
     * The native body has changed its locals without updating the old bank. */
    if(setjmp(leaving)==0) {
        (void)ppc_mftb(&cpu,0,0x80005008);
        CHECK(cpu.exception && cpu.pc!=0x80005008);
        function_exception_fallback(&machine.function_cpu,0x80005008);
    }
    CHECK(machine.function_fallback_requested && machine.native_misses==1);
    CHECK(interpreted_entries==1);
    CHECK(machine.function_cpu.instructions==4 && machine.function_work==12 && machine.clock.absolute_cycles==112);
    CHECK(cpu.srr0==0x80005008 && cpu.cr==cr && cpu.lr==lr && cpu.ctr==ctr && cpu.xer==xer && cpu.fpscr==fpscr);
    for(unsigned i=0;i<32;++i)CHECK(cpu.gpr[i]==r[i] && cpu.fpr[i]==f[i].lane[0] && cpu.ps1[i]==f[i].lane[1]);
    machine.function_cpu.frame=NULL;
    GcnNativeFloatingState a={0},b={0};DrNativeCpu* native=&machine.function_cpu;
    function_floating_save(&a,native,0x2000);
    for(unsigned i=0;i<18;++i)native->nonvolatile_fpr[i]=(DrNativeFloat){{100.0+i,-100.0-i}};
    native->fpscr=7;function_floating_save(&b,native,0x2000);
    function_floating_restore(&a,native,0); /* Leave B's physical owner bank for the lazy trap. */
    CHECK(native->fpscr==7 && native->nonvolatile_fpr[0].lane[0]==100.0);
    function_floating_restore(&a,native,0x2000);
    CHECK(native->fpscr==3);
    for(unsigned i=0;i<18;++i)CHECK(native->nonvolatile_fpr[i].lane[0]==f[i+14].lane[0] && native->nonvolatile_fpr[i].lane[1]==f[i+14].lane[1]);
    function_floating_restore(&b,native,0x2000);
    for(unsigned i=0;i<18;++i)CHECK(native->nonvolatile_fpr[i].lane[0]==100.0+i && native->nonvolatile_fpr[i].lane[1]==-100.0-i);
    function_floating_save(&a,native,0);
    CHECK(!a.valid);
    native->fpscr=11;native->nonvolatile_fpr[0]=(DrNativeFloat){{17.0,19.0}};
    function_floating_restore(&a,native,0x2000);
    CHECK(native->fpscr==11 && native->nonvolatile_fpr[0].lane[0]==17.0 && native->nonvolatile_fpr[0].lane[1]==19.0);
    puts("Real invalid-TBR fallback published live registers; suspended FP banks remain independent");return 0;
}
