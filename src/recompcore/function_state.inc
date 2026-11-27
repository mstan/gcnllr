/* SPDX-License-Identifier: MIT
 * Same-process native continuations and their caller-owned metadata. The
 * containing machine checkpoint owns RAM/devices/audio and the renderer.
 */
typedef struct {
    GcnNativeThread* thread;
    GcnNativeThread state;
} GcnFunctionThreadImage;
typedef struct {
    u32 bias;
    u32* operands;
} GcnFunctionRelImage;
struct GcnFunctionCheckpoint {
    GcnNativeMachine* owner;
    GcnNativeFiberCheckpoint* fibers;
    GcnNativeRelCheckpoint* rel;
    GcnFunctionThreadImage* threads;
    GcnFunctionRelImage* modules;
    size_t count;
    DrNativeCpu native;
    GcnNativeThread* active;
    GcnNativeThread* list;
    GcnNativeThread* retired;
    GcnNativeInterruptFrame* interrupt;
    u64 work,debug_field;
    u8 vectors;
    bool scoreboard;
};
static const DrNativeCpu* function_checkpoint_registers(const GcnFunctionCheckpoint* saved,u64* work) {
    *work=saved->work;return &saved->native;
}

static void function_checkpoint_close(GcnFunctionCheckpoint* saved) {
    if(!saved)return;
    gcn_native_fibers_checkpoint_close(saved->fibers);
    gcn_native_rel_checkpoint_close(saved->rel);
    for(size_t i=0;i<saved->count;++i) {
        GcnNativeThread* thread=saved->threads[i].thread;
        if(thread->checkpoint_refs)--thread->checkpoint_refs;
        if(!thread->checkpoint_refs && thread->inactive)function_thread_free(saved->owner,thread);
    }
    if(saved->modules)for(size_t i=0;i<dr_native_rel_code_count;++i)free(saved->modules[i].operands);
    free(saved->modules);free(saved->threads);free(saved);
}

static GcnFunctionCheckpoint* function_checkpoint_capture(GcnNativeMachine* m) {
    if(!m->function_fibers || m->function_done ||
       gcn_native_fibers_current(m->function_fibers)!=gcn_native_fibers_root(m->function_fibers))return NULL;
    GcnFunctionCheckpoint* saved=calloc(1,sizeof(*saved));
    if(!saved)return NULL;
    saved->owner=m;
    size_t count=0;
    for(GcnNativeThread* t=m->function_threads;t;t=t->next)++count;
    saved->threads=calloc(count,sizeof(*saved->threads));
    saved->modules=calloc(dr_native_rel_code_count?dr_native_rel_code_count:1,sizeof(*saved->modules));
    if(!saved->threads || !saved->modules || !(saved->fibers=gcn_native_fibers_capture(m->function_fibers)) ||
       (m->function_rels && !(saved->rel=gcn_native_rel_capture(m->function_rels))))goto failed;
    for(size_t i=0;i<dr_native_rel_code_count;++i) {
        const DrNativeRelCode* code=dr_native_rel_codes[i];
        GcnFunctionRelImage* image=saved->modules+i;
        image->bias=*code->bias;
        if(code->operand_count) {
            image->operands=malloc(code->operand_count*sizeof(u32));
            if(!image->operands)goto failed;
            memcpy(image->operands,code->operands,code->operand_count*sizeof(u32));
        }
    }
    for(GcnNativeThread* t=m->function_threads;t;t=t->next) {
        saved->threads[saved->count++]=(GcnFunctionThreadImage){t,*t};
        ++t->checkpoint_refs;
    }
    saved->native=m->function_cpu;saved->work=m->function_work;
    saved->debug_field=m->function_debug_field;
    saved->active=m->function_thread;saved->list=m->function_threads;
    saved->retired=m->function_retired;saved->interrupt=m->function_interrupt;
    saved->vectors=m->function_vectors;saved->scoreboard=m->function_scoreboard_draw;
    return saved;
failed:
    function_checkpoint_close(saved);return NULL;
}

static bool function_checkpoint_restore(GcnNativeMachine* m,const GcnFunctionCheckpoint* saved) {
    if(!saved || saved->owner!=m || !saved->active ||
       !gcn_native_fibers_restore(m->function_fibers,saved->fibers) ||
       (m->function_rels && !gcn_native_rel_restore(m->function_rels,saved->rel)))return false;
    // Fiber restore discards unretained future fibers. Keep metadata retained
    // by other snapshots, so either branch can still be restored later.
    for(GcnNativeThread* t=m->function_allocations;t;t=t->allocation_next)t->inactive=true;
    for(size_t i=0;i<saved->count;++i) {
        GcnNativeThread* t=saved->threads[i].thread;
        const GcnNativeThread* from=&saved->threads[i].state;
        t->next=from->next;t->interrupt=from->interrupt;t->saved_interrupt=from->saved_interrupt;
        t->context=from->context;t->resume_pc=from->resume_pc;t->saved=from->saved;
        memcpy(t->exit,from->exit,sizeof(t->exit));t->inactive=false;
    }
    for(GcnNativeThread* t=m->function_allocations;t;) {
        GcnNativeThread* next=t->allocation_next;
        if(t->inactive && !t->checkpoint_refs)function_thread_free(m,t);
        t=next;
    }
    memset(m->function_entries,0,(m->cpu->ram_size/4u)*sizeof(*m->function_entries));
    for(size_t i=0;i<dr_native_dol_count;++i)
        m->function_entries[(dr_native_dol_entries[i].address-0x80000000u)/4u]=dr_native_dol_entries[i].run;
    for(size_t i=0;i<dr_native_rel_code_count;++i) {
        const DrNativeRelCode* code=dr_native_rel_codes[i];
        const GcnFunctionRelImage* image=saved->modules+i;
        *code->bias=image->bias;
        if(code->operand_count)memcpy(code->operands,image->operands,code->operand_count*sizeof(u32));
        if(image->bias)for(size_t j=0;j<code->entry_count;++j)
            m->function_entries[(code->entries[j].address+image->bias-0x80000000u)/4u]=code->entries[j].run;
    }
    m->function_cpu=saved->native;m->function_work=saved->work;
    // The guest-field observation marker follows restored execution. The
    // physical input queue and its sampling clock remain host-owned.
    m->function_debug_field=saved->debug_field;
    m->function_thread=saved->active;m->function_threads=saved->list;m->function_retired=saved->retired;
    m->function_interrupt=saved->interrupt;m->function_vectors=saved->vectors;
    m->function_scoreboard_draw=saved->scoreboard;m->function_done=false;
    return true;
}
