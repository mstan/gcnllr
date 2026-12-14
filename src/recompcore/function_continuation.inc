/* SPDX-License-Identifier: GPL-3.0-or-later */
static void function_publish_state(DrNativeCpu* native,u32 pc) {
    GcnNativeMachine* m=native->host;CPUState* cpu=m->cpu;
    memcpy(cpu->gpr,native->gpr,sizeof native->gpr);
    memcpy(cpu->gpr+14,native->nonvolatile_gpr,sizeof native->nonvolatile_gpr);
    cpu->pc=pc;cpu->lr=native->lr;cpu->ctr=native->ctr;
    cpu->cr=native->cr;cpu->xer=native->xer;cpu->fpscr=native->fpscr;
    for(unsigned i=0;i<32;++i) {
        const DrNativeFloat* f=i<14?native->fpr+i:native->nonvolatile_fpr+i-14;
        cpu->fpr[i]=f->lane[0];cpu->ps1[i]=f->lane[1];
    }
}

static _Noreturn void function_fallback(DrNativeCpu* native,u32 site,u32 target,DrNativeMiss reason) {
    if(reason==DR_NATIVE_MISS_RETURN) {
        /* A nonlocal guest return already restored this bank. The suspended
         * caller's C locals and precharged block are no longer relevant. */
        native->frame=NULL;
        native->unretired=0;
    }
    dr_native_publish_frame(native);
    GcnNativeMachine* m=native->host;
    /* A fallback abandons the native C stack, including its draw scopes.
     * Restore the full view before any interpreter or fresh native entry. */
    if(m->ui_view_depth) {
        m->ui_view_depth=0;
        function_ui_view(native,1.f,0.f);
    }
    if(m->copy_view_depth) {
        m->copy_view_depth=0;
        function_copy_view(native,1.f,0.f);
    }
    if(reason==DR_NATIVE_MISS_RETURN)
        function_restart(native,site,target);
    ++m->native_misses;
    GCN_DEV(dev_miss_begin(m,site,target,(u32)reason));
    interpreter_entered(m,site,target,(u32)reason);
    if(reason==DR_NATIVE_MISS_INSTRUCTION)++m->unsupported_instructions;
    if(m->native_misses<=32)fprintf(stderr,"[system-function-native] interpreter-continuation site=%08X target=%08X reason=%u\n",site,target,(unsigned)reason);
#if GCNLLR_QA_STOP_ON_MISS
    m->failed=true;
#else
    /* Never rewind device events observed by an earlier precharged block. */
    if(native->work<m->function_work)native->work=m->function_work;
    if(native->work-m->function_work<=UINT64_MAX-m->clock.absolute_cycles)
        function_clock_commit(m,NATIVE_TIME_SERVICE);
    function_publish_state(native,target);
    m->function_fallback_requested=true;
#endif
    function_leave(m);
}

static _Noreturn void function_exception_fallback(DrNativeCpu* native,u32 pc) {
    GcnNativeMachine* m=native->host;
#if GCNLLR_DEVELOPMENT
    dr_native_publish_frame(native);
    dev_exception(m,GCN_EXCEPTION_NATIVE_FALLBACK,m->cpu->pc,native->gpr[1],native->gpr[3],native->lr);
#endif
    if(pc==native->instruction_pc && native->instructions)--native->instructions;
    function_fallback(native,pc,m->cpu->pc,DR_NATIVE_MISS_TARGET);
}
