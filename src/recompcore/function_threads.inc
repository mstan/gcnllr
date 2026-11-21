/* SPDX-License-Identifier: GPL-3.0-or-later */
typedef struct GcnNativeThread {
    struct GcnNativeThread* next;
    GcnNativeMachine* machine;
    GcnNativeFiber* fiber;
    GcnNativeInterruptFrame* interrupt;
    u32 context, resume_pc;
    jmp_buf* saved;
    jmp_buf exit;
} GcnNativeThread;

static _Noreturn void function_leave(GcnNativeMachine* m) {
    GcnNativeThread* current=m->function_thread;
    if(current && current!=m->function_root)longjmp(current->exit,1);
    longjmp(m->function_exit,1);
}

static GcnNativeThread* function_root_thread(GcnNativeMachine* m,u32 context) {
    if(m->function_root)return m->function_root;
    GcnNativeThread* root=calloc(1,sizeof(*root));
    if(!root)return NULL;
    GcnNativeFibers* fibers=gcn_native_fibers_open();
    if(!fibers) {
        free(root);
        return NULL;
    }
    root->machine=m;
    root->fiber=gcn_native_fibers_root(fibers);
    root->context=context;
    m->function_fibers=fibers;
    m->function_root=m->function_thread=m->function_threads=root;
    return root;
}

static void function_thread_save(DrNativeCpu* native,u32 context,u32 resume_pc,
                                 jmp_buf* continuation,const u32* registers) {
    GcnNativeMachine* m=native->host;
    if(!m->function_thread && !function_root_thread(m,context))
        function_unsupported(native,resume_pc,context);
    GcnNativeThread* thread=m->function_thread;
    const u32 offset=context-0x80000000u;
    if(offset>=m->cpu->ram_size || thread->context!=context || thread->saved)
        function_unsupported(native,resume_pc,context);
    /* The original SDK serialized the current context using guest registers.
     * The native caller owns its nonvolatile registers as C locals. */
    u8 high[18*4u];
    for(unsigned i=14;i<32;++i)dr_native_write_be(high+(i-14u)*4u,4,registers[i]);
    if(!host_write_ram(m,offset+14u*4u,high,sizeof(high)))
        function_unsupported(native,resume_pc,context);
    thread->resume_pc=resume_pc;
    thread->saved=continuation;
}

static void function_threads_reap(GcnNativeMachine* m) {
    GcnNativeThread* retired=m->function_retired;
    if(!retired)return;
    if(!gcn_native_fiber_discard(m->function_fibers,retired->fiber))
        function_unsupported(&m->function_cpu,m->cpu->pc,retired->context);
    GcnNativeThread** entry=&m->function_threads;
    while(*entry!=retired)entry=&(*entry)->next;
    *entry=retired->next;
    free(retired);
    m->function_retired=NULL;
}

static void function_thread_entry(void* user) {
    GcnNativeThread* thread=user;
    GcnNativeMachine* m=thread->machine;
    DrNativeCpu* native=&m->function_cpu;
    if(setjmp(thread->exit)!=0)return;
    function_threads_reap(m);
    const u32 start=m->cpu->pc;
    const u32 exit=native->lr;
    dr_native_linked(native,start,start)(native,m->function_memory.base);
    dr_native_linked(native,start,exit)(native,m->function_memory.base);
    function_unsupported(native,start,exit);
}

static _Noreturn void function_thread_resume(GcnNativeThread* thread) {
    GcnNativeMachine* m=thread->machine;
    const u32 target=m->cpu->pc;
    if(thread->interrupt && thread->interrupt->pc==target)
        dr_native_resume_context(thread->interrupt->returned);
    if(thread->saved && thread->resume_pc==target) {
        jmp_buf* continuation=thread->saved;
        thread->saved=NULL;
        dr_native_resume_context(*continuation);
    }
    function_unsupported(&m->function_cpu,target,thread->context);
}

static u32 function_context_address(GcnNativeMachine* m) {
    const u8* active=function_ram(m,0xd4u,4);
    return active ? dr_native_read_be(active,4) : 0;
}

static _Noreturn void function_thread_switch(DrNativeCpu* native,u32 observer) {
    GcnNativeMachine* m=native->host;
    if(!m->function_thread && (!m->function_interrupt ||
       !function_root_thread(m,m->function_interrupt->context)))
        function_unsupported(native,observer,m->cpu->pc);
    const u32 context=function_context_address(m);
    if(context-0x80000000u>=m->cpu->ram_size)
        function_unsupported(native,observer,context);

    GcnNativeThread* source=m->function_thread;
    source->interrupt=m->function_interrupt;
    GcnNativeThread* target=m->function_threads;
    while(target && target->context!=context)target=target->next;
    if(!target) {
        /* A newly scheduled context enters a complete compiled function.
         * Interior continuations are only resumed on an existing C stack. */
        (void)dr_native_linked(native,observer,m->cpu->pc);
        target=calloc(1,sizeof(*target));
        if(!target)function_unsupported(native,observer,context);
        target->context=context;
        target->machine=m;
        target->fiber=gcn_native_fiber_create(m->function_fibers,function_thread_entry,target);
        if(!target->fiber) {
            free(target);
            function_unsupported(native,observer,context);
        }
        target->next=m->function_threads;
        m->function_threads=target;
    }
    if(source==target)function_thread_resume(target);
    if(source!=m->function_root) {
        const u32 offset=source->context-0x80000000u;
        const u8* state=function_ram(m,offset+0x2c8u,2);
        if(!state)function_unsupported(native,observer,source->context);
        const u32 status=dr_native_read_be(state,2);
        if(status==0 || status==8u)m->function_retired=source;
    }

    ++m->function_switches;
    m->function_thread=target;
    m->function_interrupt=target->interrupt;
    if(!gcn_native_fiber_switch_to(m->function_fibers,target->fiber)) {
        /* The portable baton wakes suspended workers during root teardown.
         * Unwind this worker's own entry without touching the active owner. */
        if(source!=m->function_root)longjmp(source->exit,1);
        function_unsupported(native,observer,context);
    }
    if(m->failed || m->quit) {
        if(source!=m->function_root)longjmp(source->exit,1);
        longjmp(m->function_exit,1);
    }
    if(m->function_thread!=source)function_unsupported(native,observer,context);
    function_threads_reap(m);
    function_thread_resume(source);
}

static void function_threads_close(GcnNativeMachine* m) {
    gcn_native_fibers_close(m->function_fibers);
    GcnNativeThread* thread=m->function_threads;
    while(thread) {
        GcnNativeThread* next=thread->next;
        free(thread);
        thread=next;
    }
    m->function_fibers=NULL;
    m->function_root=m->function_thread=m->function_threads=m->function_retired=NULL;
}
