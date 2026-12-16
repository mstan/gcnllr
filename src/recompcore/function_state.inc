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
    bool withdrawn;
} GcnFunctionRelImage;
struct GcnFunctionCheckpoint {
    GcnNativeMachine* owner;
    GcnNativeFiberCheckpoint* fibers;
    GcnNativeRelCheckpoint* rel;
    GcnFunctionThreadImage* threads;
    GcnFunctionRelImage* modules;
    bool code_dirty;
    u8* dol_valid;
    u32* enter_pages;
    size_t invalid,withdrawn;
    size_t count;
    DrNativeCpu native;
    GcnNativeThread* active;
    GcnNativeThread* list;
    GcnNativeThread* retired;
    GcnNativeInterruptFrame* interrupt;
    u64 work,debug_field;
    jmp_buf restart;
    float ui_view_scale,ui_view_anchor,ui_view_stack[64][2];
    u32 ui_view_depth;
    bool ui_view_ready;
    float copy_view_ax,copy_view_bx,copy_view_stack[8][2];
    u32 copy_view_depth;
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
    free(saved->dol_valid);free(saved->enter_pages);
    free(saved->modules);free(saved->threads);free(saved);
}

static GcnFunctionCheckpoint* function_checkpoint_capture(GcnNativeMachine* m) {
    if(!m->function_fibers || m->function_done ||
       gcn_native_fibers_current(m->function_fibers)!=gcn_native_fibers_root(m->function_fibers))return NULL;
    GcnFunctionCheckpoint* saved=calloc(1,sizeof(*saved));
    if(!saved)return NULL;
    saved->owner=m;
    // A future branch may have linked, invalidated or withdrawn executable code.
    // Retain the exact publication map, even when a refresh is still pending.
    saved->code_dirty=m->function_code_dirty;
    saved->invalid=m->function_invalid_entries;
    saved->withdrawn=m->function_withdrawn_rel;
    const size_t bytes=(m->function_cpu.enter_page_count+31u)/32u*sizeof(u32);
    saved->enter_pages=malloc(bytes);
    saved->dol_valid=malloc(dr_native_dol_count);
    if(!saved->enter_pages || !saved->dol_valid)goto failed;
    memcpy(saved->enter_pages,m->function_enter_pages,bytes);
    for(size_t i=0;i<dr_native_dol_count;++i) {
        const DrNativeEntry* entry=dr_native_dol_entries+i;
        saved->dol_valid[i]=m->function_entries[(entry->address-GC_RAM_BASE)/4u]==entry->run;
    }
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
        image->withdrawn=m->function_rel_withdrawn[i];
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
    memcpy(saved->restart,m->function_restart,sizeof(jmp_buf));
    saved->ui_view_scale=m->ui_view_scale;
    saved->ui_view_anchor=m->ui_view_anchor;
    memcpy(saved->ui_view_stack,m->ui_view_stack,sizeof(m->ui_view_stack));
    saved->ui_view_depth=m->ui_view_depth;
    saved->ui_view_ready=m->ui_view_ready;
    saved->copy_view_ax=m->copy_view_ax;
    saved->copy_view_bx=m->copy_view_bx;
    memcpy(saved->copy_view_stack,m->copy_view_stack,sizeof(m->copy_view_stack));
    saved->copy_view_depth=m->copy_view_depth;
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
        t->frame=from->frame;t->floating=from->floating;
        memcpy(t->restart,from->restart,sizeof(t->restart));
        memcpy(t->exit,from->exit,sizeof(t->exit));t->inactive=false;
    }
    for(GcnNativeThread* t=m->function_allocations;t;) {
        GcnNativeThread* next=t->allocation_next;
        if(t->inactive && !t->checkpoint_refs)function_thread_free(m,t);
        t=next;
    }
    // Only linked modules can move. Remove the old bindings before publishing
    // any saved addresses, since different modules can occupy the same space.
    for(size_t i=0;i<dr_native_rel_code_count;++i) {
        const DrNativeRelCode* code=dr_native_rel_codes[i];
        const u32 bias=*code->bias;
        if(!bias || m->function_rel_withdrawn[i])continue;
        for(size_t j=0;j<code->entry_count;++j) {
            const DrNativeEntry* entry=code->entries+j;
            m->function_entries[(entry->address+bias-GC_RAM_BASE)/4u]=NULL;
            function_points_mark(m,entry->continuations,bias,false);
        }
    }
    m->function_code_dirty=saved->code_dirty;
    m->function_invalid_entries=saved->invalid;
    m->function_withdrawn_rel=saved->withdrawn;
    memcpy(m->function_enter_pages,saved->enter_pages,(saved->native.enter_page_count+31u)/32u*sizeof(u32));
    for(size_t i=0;i<dr_native_dol_count;++i) {
        const DrNativeEntry* entry=dr_native_dol_entries+i;
        m->function_entries[(entry->address-GC_RAM_BASE)/4u]=saved->dol_valid[i]?entry->run:NULL;
    }
    for(size_t i=0;i<dr_native_rel_code_count;++i) {
        const DrNativeRelCode* code=dr_native_rel_codes[i];
        const GcnFunctionRelImage* image=saved->modules+i;
        *code->bias=image->bias;
        m->function_rel_withdrawn[i]=image->withdrawn;
        if(code->operand_count)memcpy(code->operands,image->operands,code->operand_count*sizeof(u32));
        if(!image->bias || image->withdrawn)continue;
        for(size_t j=0;j<code->entry_count;++j) {
            const DrNativeEntry* entry=code->entries+j;
            m->function_entries[(entry->address+image->bias-GC_RAM_BASE)/4u]=entry->run;
            function_points_mark(m,entry->continuations,image->bias,true);
        }
    }
    memcpy(m->function_restart,saved->restart,sizeof(jmp_buf));
    m->ui_view_scale=saved->ui_view_scale;
    m->ui_view_anchor=saved->ui_view_anchor;
    memcpy(m->ui_view_stack,saved->ui_view_stack,sizeof(m->ui_view_stack));
    m->ui_view_depth=saved->ui_view_depth;
    m->ui_view_ready=saved->ui_view_ready;
    m->copy_view_ax=saved->copy_view_ax;
    m->copy_view_bx=saved->copy_view_bx;
    memcpy(m->copy_view_stack,saved->copy_view_stack,sizeof(m->copy_view_stack));
    m->copy_view_depth=saved->copy_view_depth;
    m->function_cpu=saved->native;function_update_enter(m);m->function_work=saved->work;
    // The guest-field observation marker follows restored execution. The
    // physical input queue and its sampling clock remain host-owned.
    m->function_debug_field=saved->debug_field;
    m->function_thread=saved->active;m->function_threads=saved->list;m->function_retired=saved->retired;
    m->function_interrupt=saved->interrupt;m->function_vectors=saved->vectors;
    m->function_scoreboard_draw=saved->scoreboard;m->function_done=false;
    return true;
}
