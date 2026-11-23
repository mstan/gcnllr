/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "backend/native_function_abi.h"
#include "gcnllr/native_fiber.h"
#include "gcnllr/recompcore_frame_cost.h"
#include <setjmp.h>

/* The fixture runs the real scheduling and fiber switch code with a small
 * guest address space and explicit resume points. */
typedef struct GcnNativeInterruptFrame {u32 pc,context;} GcnNativeInterruptFrame;
typedef struct {u32 pc,ram_size;} FixtureCpu;
typedef struct GcnNativeMachine {
    FixtureCpu* cpu;
    struct {u8* base;} function_memory;
    DrNativeCpu function_cpu;
    GcnNativeInterruptFrame* function_interrupt;
    struct GcnNativeThread *function_thread,*function_root,*function_threads,*function_retired;
    GcnNativeFibers* function_fibers;
    u64 function_switches,function_resume_events[GCN_RESUME_EVENT_COUNT];
    jmp_buf function_exit;
    bool failed,quit;
} GcnNativeMachine;

static _Noreturn void function_unsupported(DrNativeCpu* native,u32 pc,u32 detail) {
    (void)native;(void)pc;(void)detail;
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

#include "../src/recompcore/function_threads.inc"

#define ROOT_CONTEXT UINT32_C(0x80000100)
#define CHILD_CONTEXT UINT32_C(0x80000800)
#define ROOT_RESUME UINT32_C(0x80000010)
#define CHILD_ENTRY UINT32_C(0x80000040)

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

int main(void) {
    static GcnNativeMachine m;
    static FixtureCpu cpu;
    static u8 ram[0x1000];
    static DrNativeFunction linked[64];
    unsigned char self_resume,fiber_return;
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
    const bool passed=m.function_cpu.resume==&fiber_return && m.function_thread==m.function_root &&
        m.function_switches==2 && m.function_resume_events[GCN_RESUME_AFTER_FIBER_SWITCH]==1;
    m.function_cpu.resume=NULL;
    function_threads_close(&m);
    return !passed;
}
