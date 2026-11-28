/* SPDX-License-Identifier: GPL-3.0-or-later */
typedef struct GcnNativeThread {
    struct GcnNativeThread* next;
    struct GcnNativeThread* allocation_next;
    GcnNativeMachine* machine;
    GcnNativeFiber* fiber;
    GcnNativeInterruptFrame* interrupt;
    uintptr_t saved_interrupt;
    u32 context, resume_pc;
    void* saved;
    unsigned checkpoint_refs;
    bool inactive;
    jmp_buf exit;
} GcnNativeThread;

static _Noreturn void function_leave(GcnNativeMachine* m) {
    GcnNativeThread* current=m->function_thread;
    /* Never jump from a guest stack to the controller's stack. Besides the
     * continuation, the OS fiber owns its stack bounds and exception state. */
    if(current && m->function_fibers &&
       gcn_native_fibers_current(m->function_fibers)!=gcn_native_fibers_root(m->function_fibers))
        longjmp(current->exit,1);
    longjmp(m->function_exit,1);
}

static GcnNativeThread* function_root_thread(GcnNativeMachine* m,u32 context) {
    GcnNativeThread* root=m->function_root;
    if(!root) {
        // Retain the original main-thread root on thread-baton platforms;
        // moving SDL/graphics ownership to a new OS thread is not portable.
        root=calloc(1,sizeof(*root));
        if(!root)return NULL;
        GcnNativeFibers* fibers=gcn_native_fibers_open();
        if(!fibers){free(root);return NULL;}
        root->machine=m;root->fiber=gcn_native_fibers_root(fibers);
        m->function_fibers=fibers;
        m->function_root=m->function_thread=m->function_threads=m->function_allocations=root;
    }
    if(root && !root->context)root->context=context;
    return root;
}

static bool function_threads_open(GcnNativeMachine* m,GcnNativeFiberEntry entry) {
    GcnNativeThread* root=calloc(1,sizeof(*root));
    if(!root)return false;
#ifdef GCNLLR_GAME_STATE
    GcnNativeFibers* fibers=gcn_native_fibers_open_checkpointable();
#else
    GcnNativeFibers* fibers=gcn_native_fibers_open();
#endif
    if(!fibers) {free(root);return false;}
    root->machine=m;
    root->fiber=gcn_native_fiber_create(fibers,entry,root);
    if(!root->fiber) {gcn_native_fibers_close(fibers);free(root);return false;}
    m->function_fibers=fibers;
    m->function_root=m->function_thread=m->function_threads=m->function_allocations=root;
    m->function_done=m->function_input_boundary=false;
    m->function_controlled=true;
    return true;
}

static void function_thread_free(GcnNativeMachine* m,GcnNativeThread* thread) {
    GcnNativeThread** at=&m->function_allocations;
    while(*at && *at!=thread)at=&(*at)->allocation_next;
    if(*at) {*at=thread->allocation_next;free(thread);}
}

/* Sample the original SDK save's caller and its parent. The generated ABI
 * publishes the guest stack pointer at this call boundary. The guest's own
 * frame links supply return PCs even though execution is on the host stack. */
static void function_sample_thread_save(GcnNativeMachine* m,u32 sp) {
    const u8* frame=function_ram(m,sp-0x80000000u,4);
    if(!frame)return;
    const u32 caller_sp=dr_native_read_be(frame,4);
    if(caller_sp<=sp)return;
    const u8* caller_frame=function_ram(m,caller_sp-0x80000000u,8);
    if(!caller_frame)return;
    const u32 caller=dr_native_read_be(caller_frame+4,4);
    const u32 parent_sp=dr_native_read_be(caller_frame,4);
    const u8* parent_frame=parent_sp>caller_sp
        ? function_ram(m,parent_sp-0x80000000u,8) : NULL;
    const u32 parent=parent_frame ? dr_native_read_be(parent_frame+4,4) : 0u;
    for(unsigned i=0;i<sizeof(m->function_save_callers)/sizeof(m->function_save_callers[0]);i++) {
        if(m->function_save_callers[i].samples &&
           (m->function_save_callers[i].caller!=caller || m->function_save_callers[i].parent!=parent))
            continue;
        m->function_save_callers[i].caller=caller;
        m->function_save_callers[i].parent=parent;
        ++m->function_save_callers[i].samples;
        break;
    }
}

static void function_thread_save(DrNativeCpu* native,u32 context,u32 resume_pc,
                                 void* continuation,const u32* registers) {
    GcnNativeMachine* m=native->host;
    if(m->function_thread==m->function_root)
        (void)function_root_thread(m,context);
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
    thread->saved_interrupt=(uintptr_t)m->function_interrupt;
    if((++m->function_resume_events[GCN_RESUME_THREAD_SAVE]&4095u)==0)
        function_sample_thread_save(m,registers[1]);
}

static void function_threads_reap(GcnNativeMachine* m) {
    GcnNativeThread* retired=m->function_retired;
    if(!retired)return;
    if(!gcn_native_fiber_discard(m->function_fibers,retired->fiber))
        function_unsupported(&m->function_cpu,m->cpu->pc,retired->context);
    GcnNativeThread** entry=&m->function_threads;
    while(*entry!=retired)entry=&(*entry)->next;
    *entry=retired->next;
    retired->inactive=true;
    if(!retired->checkpoint_refs)function_thread_free(m,retired);
    m->function_retired=NULL;
}

static void function_thread_entry(void* user) {
    GcnNativeThread* thread=user;
    GcnNativeMachine* m=thread->machine;
    DrNativeCpu* native=&m->function_cpu;
    if(setjmp(thread->exit)!=0) {
        m->function_done=true;
        return; /* The fiber returns directly to the controller. */
    }
    function_threads_reap(m);
    const u32 start=m->cpu->pc;
    const u32 exit=native->lr;
    dr_native_linked(native,start,start)(native,m->function_memory.base);
    if(native->resume)function_unsupported(native,start,thread->context);
    dr_native_linked(native,start,exit)(native,m->function_memory.base);
    function_unsupported(native,start,exit);
}

static void function_thread_resume(GcnNativeThread* thread,bool switched) {
    GcnNativeMachine* m=thread->machine;
    const u32 target=m->cpu->pc;
    if(thread->interrupt && thread->interrupt->pc==target) {
        if(thread->interrupt!=m->function_interrupt)
            ++m->function_resume_events[GCN_RESUME_FOREIGN_INTERRUPT];
        function_resume(m,thread->interrupt,switched ? GCN_RESUME_AFTER_FIBER_SWITCH : GCN_RESUME_SELF_INTERRUPT);
        return;
    }
    if(thread->saved && thread->resume_pc==target) {
        void* continuation=thread->saved;
        thread->saved=NULL;
        if(thread->saved_interrupt!=(uintptr_t)m->function_interrupt)
            ++m->function_resume_events[GCN_RESUME_FOREIGN_INTERRUPT];
        thread->saved_interrupt=0;
        function_resume(m,continuation,switched ? GCN_RESUME_AFTER_FIBER_SWITCH : GCN_RESUME_SELF_SAVED);
        return;
    }
    function_unsupported(&m->function_cpu,target,thread->context);
}

static u32 function_context_address(GcnNativeMachine* m) {
    const u8* active=function_ram(m,0xd4u,4);
    return active ? dr_native_read_be(active,4) : 0;
}

static void function_thread_switch(DrNativeCpu* native,u32 observer) {
    GcnNativeMachine* m=native->host;
    if(m->function_thread==m->function_root && m->function_interrupt)
        (void)function_root_thread(m,m->function_interrupt->context);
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
        target->allocation_next=m->function_allocations;
        m->function_allocations=target;
    }
    if(source==target) {
        function_thread_resume(target,false);
        return;
    }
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
        if(!m->function_controlled && source==m->function_root)longjmp(m->function_exit,1);
        longjmp(source->exit,1);
    }
    if(m->failed || m->quit) {
        if(!m->function_controlled && source==m->function_root)longjmp(m->function_exit,1);
        longjmp(source->exit,1);
    }
    if(m->function_thread!=source)function_unsupported(native,observer,context);
    function_threads_reap(m);
    function_thread_resume(source,true);
}

static void function_threads_close(GcnNativeMachine* m) {
    gcn_native_fibers_close(m->function_fibers);
    GcnNativeThread* thread=m->function_allocations;
    while(thread) {
        GcnNativeThread* next=thread->allocation_next;
        free(thread);
        thread=next;
    }
    m->function_fibers=NULL;
    m->function_root=m->function_thread=m->function_threads=m->function_retired=NULL;
    m->function_allocations=NULL;
    m->function_controlled=false;
}
