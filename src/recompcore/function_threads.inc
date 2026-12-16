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
    DrNativeFrame* frame;
    GcnNativeFloatingState floating;
    unsigned checkpoint_refs;
    bool inactive;
    jmp_buf exit;
    jmp_buf restart;
} GcnNativeThread;

static _Noreturn void function_leave(GcnNativeMachine* m) {
    GcnNativeThread* current=m->function_thread;
    if(m->function_fallback_requested && current && current!=m->function_root) {
        /* Return on the root fiber before unwinding its C stack. The guest's
         * full architectural state has already been published for interpretation. */
        m->function_thread=m->function_root;
        (void)gcn_native_fiber_switch_to(m->function_fibers,m->function_root->fiber);
        /* The portable thread backend wakes suspended fibers during close. */
        longjmp(current->exit,1);
    }
    if(current && (m->function_controlled || current!=m->function_root))longjmp(current->exit,1);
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
    function_floating_save(&thread->floating,native,m->cpu->msr);
    if((++m->function_resume_events[GCN_RESUME_THREAD_SAVE]&4095u)==0)
        function_sample_thread_save(m,registers[1]);
}

static void function_threads_reap(GcnNativeMachine* m) {
    GcnNativeThread* retired=m->function_retired;
    if(!retired)return;
    if(!gcn_native_fiber_discard(m->function_fibers,retired->fiber))
        function_fallback(&m->function_cpu,m->cpu->pc,m->cpu->pc,DR_NATIVE_MISS_TARGET);
    GcnNativeThread** entry=&m->function_threads;
    while(*entry!=retired)entry=&(*entry)->next;
    *entry=retired->next;
    retired->inactive=true;
    if(!retired->checkpoint_refs)function_thread_free(m,retired);
    m->function_retired=NULL;
}

/* The guest moved the current thread to `pc` with no suspended native frame
 * there. Its C frames on this fiber are stale: run native code again from
 * the fiber's base at `pc`, or interpret when `pc` has no native body. */
static _Noreturn void function_restart(DrNativeCpu* native,u32 site,u32 pc) {
    GcnNativeMachine* m=native->host;
    if(!function_native_at(m,pc,NULL))function_fallback(native,site,pc,DR_NATIVE_MISS_TARGET);
    GcnNativeThread* current=m->function_thread;
    if(current) {
        current->saved=NULL;
        current->saved_interrupt=0;
        current->interrupt=NULL;
    }
    /* Interrupt frames of this thread lived on the discarded C frames. */
    m->function_interrupt=NULL;
    native->frame=NULL;native->resume=NULL;
    native->continue_pc=0;native->unretired=0;
    m->cpu->pc=pc;
    if(++m->function_restarts<=32)
        fprintf(stderr,"[system-function-native] native restart site=%08X pc=%08X\n",site,pc);
    longjmp(current && current!=m->function_root ? current->restart : m->function_restart,1);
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
    /* A new context starts at a verified entry or call-return point; a
     * restart re-enters here with its new PC. Returns climb natively. */
    (void)setjmp(thread->restart);
    const u32 end=function_run_native(m,m->cpu->pc);
    function_fallback(native,end,end,DR_NATIVE_MISS_TARGET);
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
        function_floating_restore(&thread->floating,&m->function_cpu,m->cpu->msr);
        void* continuation=thread->saved;
        thread->saved=NULL;
        if(thread->saved_interrupt!=(uintptr_t)m->function_interrupt)
            ++m->function_resume_events[GCN_RESUME_FOREIGN_INTERRUPT];
        thread->saved_interrupt=0;
        function_resume(m,continuation,switched ? GCN_RESUME_AFTER_FIBER_SWITCH : GCN_RESUME_SELF_SAVED);
        return;
    }
    /* A valid guest context can name an interior PC with no suspended C
     * continuation. Restart this fiber there natively, or interpret. */
    function_restart(&m->function_cpu,target,target);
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
        function_fallback(native,observer,m->cpu->pc,DR_NATIVE_MISS_TARGET);
    const u32 context=function_context_address(m);
    if(context-0x80000000u>=m->cpu->ram_size)
        function_fallback(native,observer,m->cpu->pc,DR_NATIVE_MISS_TARGET);

    GcnNativeThread* source=m->function_thread;
    source->interrupt=m->function_interrupt;
    source->frame=native->frame;
    GcnNativeThread* target=m->function_threads;
    while(target && target->context!=context)target=target->next;
    if(!target) {
        /* A newly scheduled context enters a verified function or one of its
         * call-return points; any other interior PC is interpreted. */
        if(!function_native_at(m,m->cpu->pc,NULL))
            function_fallback(native,observer,m->cpu->pc,DR_NATIVE_MISS_TARGET);
        target=calloc(1,sizeof(*target));
        if(!target)function_fallback(native,observer,m->cpu->pc,DR_NATIVE_MISS_TARGET);
        target->context=context;
        target->machine=m;
        target->fiber=gcn_native_fiber_create(m->function_fibers,function_thread_entry,target);
        if(!target->fiber) {
            free(target);
            function_fallback(native,observer,m->cpu->pc,DR_NATIVE_MISS_TARGET);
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
        if(!state)function_fallback(native,observer,m->cpu->pc,DR_NATIVE_MISS_TARGET);
        const u32 status=dr_native_read_be(state,2);
        if(status==0 || status==8u)m->function_retired=source;
    }

    ++m->function_switches;
    m->function_thread=target;
    m->function_interrupt=target->interrupt;
    native->frame=target->frame;
    if(!gcn_native_fiber_switch_to(m->function_fibers,target->fiber)) {
        m->function_thread=source;
        m->function_interrupt=source->interrupt;
        native->frame=source->frame;
        /* The portable baton wakes suspended workers during root teardown.
         * Unwind this worker's own entry without touching the active owner. */
        if(m->failed || m->quit || m->function_fallback_requested) {
            if(m->function_controlled || source!=m->function_root)longjmp(source->exit,1);
            longjmp(m->function_exit,1);
        }
        /* RFI already installed the guest target and register bank. */
        function_fallback(native,observer,m->cpu->pc,DR_NATIVE_MISS_TARGET);
    }
    if(m->failed || m->quit || m->function_fallback_requested) {
        if(m->function_controlled || source!=m->function_root)longjmp(source->exit,1);
        longjmp(m->function_exit,1);
    }
    if(m->function_thread!=source) {
        m->function_thread=source;m->function_interrupt=source->interrupt;native->frame=source->frame;
        function_fallback(native,observer,m->cpu->pc,DR_NATIVE_MISS_TARGET);
    }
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
