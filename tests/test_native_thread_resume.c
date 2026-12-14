/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "backend/native_function_abi.h"
#include "gcnllr/native_fiber.h"
#include "gcnllr/recompcore_frame_cost.h"
#include <setjmp.h>
#include <stdio.h>

/* The fixture runs the real scheduling and fiber switch code with a small
 * guest address space and explicit resume points. */
typedef struct GcnNativeInterruptFrame {u32 pc,context;} GcnNativeInterruptFrame;
typedef struct {u32 pc,ram_size,msr;} FixtureCpu;
typedef struct GcnNativeMachine {
    FixtureCpu* cpu;
    struct {u8* base;} function_memory;
    DrNativeCpu function_cpu;
    GcnNativeInterruptFrame* function_interrupt;
    struct GcnNativeThread *function_thread,*function_root,*function_threads,*function_retired;
    GcnNativeFibers* function_fibers;
    u64 function_switches,function_resume_events[GCN_RESUME_EVENT_COUNT];
    u64 function_restarts;
    jmp_buf function_exit,function_restart;
    struct { u32 caller,parent; u64 samples; } function_save_callers[32];
    bool failed,quit,function_fallback_requested;
} GcnNativeMachine;

static _Noreturn void function_unsupported(DrNativeCpu* native,u32 pc,u32 detail) {
    (void)native;(void)pc;(void)detail;
    abort();
}

static _Noreturn void function_fallback(DrNativeCpu* native,u32 site,u32 target,DrNativeMiss reason) {
    (void)native;(void)site;(void)target;(void)reason;
    abort();
}

static u8* function_ram(GcnNativeMachine* m,u32 offset,u32 size) {
    return offset<=m->cpu->ram_size && size<=m->cpu->ram_size-offset
        ? m->function_memory.base+offset : NULL;
}

static bool host_write_ram(GcnNativeMachine* m,u32 offset,const u8* source,u32 size) {
    u8* target=function_ram(m,offset,size);
    if(!target)return false;
    memcpy(target,source,size);
    return true;
}

static void function_resume(GcnNativeMachine* m,void* continuation,GcnNativeResumeEvent event) {
    if(!continuation || m->function_cpu.resume)abort();
    ++m->function_resume_events[event];
    m->function_cpu.resume=continuation;
}

#define ROOT_CONTEXT UINT32_C(0x80000100)
#define CHILD_CONTEXT UINT32_C(0x80000800)
#define POINT_CONTEXT UINT32_C(0x80000a00)
#define ROOT_RESUME UINT32_C(0x80000010)
#define ROOT_POINT UINT32_C(0x80000020)
#define CHILD_ENTRY UINT32_C(0x80000040)
#define CHILD_POINT UINT32_C(0x80000060)

static void child_continue(DrNativeCpu*,u8*);
static unsigned continued;

/* Entries come from the linked table; two call-return points stand in for
 * catalog continuations of verified bodies. */
static DrNativeFunction function_native_at(GcnNativeMachine* m,u32 pc,u32* continue_pc) {
    if(continue_pc)*continue_pc=0;
    const u32 offset=pc-0x80000000u;
    if(offset<m->cpu->ram_size && m->function_cpu.linked[offset/4u])return m->function_cpu.linked[offset/4u];
    if(pc!=CHILD_POINT && pc!=ROOT_POINT)return NULL;
    if(continue_pc)*continue_pc=pc;
    return child_continue;
}

/* The production loop lives in function_cpu.inc; this is its contract. */
static u32 function_run_native(GcnNativeMachine* m,u32 pc) {
    for(;;) {
        u32 start;
        const DrNativeFunction run=function_native_at(m,pc,&start);
        if(!run)return pc;
        m->function_cpu.continue_pc=start;
        run(&m->function_cpu,m->function_memory.base);
        if(m->function_cpu.resume)abort();
        pc=m->function_cpu.lr&~3u;
    }
}

#include "../src/recompcore/function_floating.inc"
#include "../src/recompcore/function_threads.inc"

static void select_thread(GcnNativeMachine* m,u32 context,u32 pc) {
    dr_native_write_be(m->function_memory.base+0xd4u,4,context);
    m->cpu->pc=pc;
    function_thread_switch(&m->function_cpu,pc);
}

static void child_entry(DrNativeCpu* native,u8* memory) {
    (void)memory;
    GcnNativeMachine* m=native->host;
    if(m->function_thread->context!=CHILD_CONTEXT || native->resume)abort();
    select_thread(m,ROOT_CONTEXT,ROOT_RESUME);
    abort();
}

/* A new context whose PC is a call-return point starts there on its fiber. */
static void child_continue(DrNativeCpu* native,u8* memory) {
    (void)memory;
    GcnNativeMachine* m=native->host;
    if(native->continue_pc!=CHILD_POINT || m->function_thread->context!=POINT_CONTEXT || native->resume)abort();
    ++continued;
    select_thread(m,ROOT_CONTEXT,ROOT_RESUME);
    abort();
}

/* An interrupt return restores its captured bank unless another context
 * owns the physical bank through the SDK's lazy FPU. */
static bool interrupt_return_keeps_foreign_owner(void) {
    static DrNativeCpu native;
    DrNativeFloat fpr[14],nonvolatile[18];
    for(unsigned i=0;i<14;++i)fpr[i].lane[0]=fpr[i].lane[1]=1.0+i;
    for(unsigned i=0;i<18;++i)nonvolatile[i].lane[0]=nonvolatile[i].lane[1]=100.0+i;
    const u32 owners[]={0u,CHILD_CONTEXT,ROOT_CONTEXT};
    for(unsigned k=0;k<3;++k) {
        memset(&native,0,sizeof native);
        native.nonvolatile_fpr[17].lane[0]=4503599627370496.0;
        native.fpscr=7u;
        const bool restored=function_floating_interrupt_return(&native,fpr,nonvolatile,3u,owners[k],CHILD_CONTEXT);
        const bool expect=k<2u;
        if(restored!=expect)return false;
        if(expect && (native.fpr[13].lane[0]!=14.0 || native.nonvolatile_fpr[17].lane[0]!=117.0 || native.fpscr!=3u))
            return false;
        if(!expect && (native.fpr[13].lane[0]!=0.0 ||
                       native.nonvolatile_fpr[17].lane[0]!=4503599627370496.0 || native.fpscr!=7u))
            return false;
    }
    return true;
}

int main(void) {
    if(!interrupt_return_keeps_foreign_owner())return 6;
    static GcnNativeMachine m;
    static FixtureCpu cpu;
    static u8 ram[0x1000];
    static DrNativeFunction linked[64];
    unsigned char self_resume,fiber_return,point_return;
    u32 registers[32]={0};
    m.cpu=&cpu;
    m.cpu->ram_size=sizeof(ram);
    m.function_memory.base=ram;
    m.function_cpu.host=&m;
    m.function_cpu.linked=linked;
    linked[(CHILD_ENTRY-0x80000000u)/4u]=child_entry;
    function_thread_save(&m.function_cpu,ROOT_CONTEXT,ROOT_RESUME,&self_resume,registers);
    select_thread(&m,ROOT_CONTEXT,ROOT_RESUME);
    if(m.function_cpu.resume!=&self_resume || m.function_switches!=0 ||
       m.function_resume_events[GCN_RESUME_SELF_SAVED]!=1)return 2;
    m.function_cpu.resume=NULL;
    function_thread_save(&m.function_cpu,ROOT_CONTEXT,ROOT_RESUME,&fiber_return,registers);
    select_thread(&m,CHILD_CONTEXT,CHILD_ENTRY);
    if(m.function_cpu.resume!=&fiber_return || m.function_thread!=m.function_root ||
       m.function_switches!=2 || m.function_resume_events[GCN_RESUME_AFTER_FIBER_SWITCH]!=1)return 3;
    m.function_cpu.resume=NULL;
    function_thread_save(&m.function_cpu,ROOT_CONTEXT,ROOT_RESUME,&point_return,registers);
    select_thread(&m,POINT_CONTEXT,CHILD_POINT);
    if(continued!=1 || m.function_cpu.resume!=&point_return || m.function_switches!=4)return 4;
    m.function_cpu.resume=NULL;
    /* Switching back to a context at a PC with no suspended frame restarts the
     * fiber natively there and drops its stale saved continuation. */
    function_thread_save(&m.function_cpu,ROOT_CONTEXT,ROOT_RESUME,&self_resume,registers);
    if(setjmp(m.function_restart)==0) {
        select_thread(&m,ROOT_CONTEXT,ROOT_POINT);
        return 5;
    }
    const bool passed=m.cpu->pc==ROOT_POINT && m.function_restarts==1 && !m.function_root->saved &&
        m.function_thread==m.function_root && !m.function_cpu.resume;
    function_threads_close(&m);
    return !passed;
}
