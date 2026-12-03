/* SPDX-License-Identifier: GPL-3.0-or-later */
extern const DrNativeEntry dr_native_dol_entries[];
extern const size_t dr_native_dol_count;
extern const u32 dr_native_dol_entry;
extern const u32 dr_native_dol_observed_entry;
extern const u32 dr_native_thread_load_rfi;
extern const DrNativeCodeSection dr_native_dol_code[];
extern const size_t dr_native_dol_code_count;
extern const DrNativeRelCode* const dr_native_rel_codes[];
extern const size_t dr_native_rel_code_count;

bool gcn_native_keyboard_mouse(DrNativeCpu* native,u32 port,u32 consume,
                               GcnllrKeyboardMouseInput* output) {
#if defined(GCNLLR_NATIVE_RENDERER) && !defined(GCNLLR_SOFTWARE_GRAPHICS)
    GcnNativeMachine* m=native->host;
#ifdef GCNLLR_NATIVE_DEBUG
    if(m->keyboard_mouse_overrides&(1u<<port)) {
        GcnllrKeyboardMouseInput* sample=&m->keyboard_mouse_inputs[port];
        *output=*sample;
        if(consume&GCNLLR_MOUSE_TAKE_AIM)sample->yaw=sample->pitch=0;
        if(consume&GCNLLR_MOUSE_TAKE_VISOR)sample->visor_step=0;
        return true;
    }
#endif
#ifdef GCNLLR_RECOMP_NETPLAY
    GcnNetplay* net=&m->netplay;
    if(gcn_netplay_active(net)) {
        // Arm the selected local device from gameplay, then consume only the
        // input published for this simulation tick, including for the owner.
        if(!net->input_playback && port==net->ports[net->local_slot] && !net->local_override) {
            GcnllrKeyboardMouseInput local;
            gcnllr_native_gx_keyboard_mouse(0,consume & (GCNLLR_MOUSE_NO_ACTIVATE |
                                           GCNLLR_MOUSE_COMBAT | GCNLLR_MOUSE_MORPH_BALL),&local);
        }
        for(unsigned slot=0;slot<net->count;++slot) {
            if(net->ports[slot]!=port || !(net->mouse_slots&(1u<<slot)))continue;
            GcnllrKeyboardMouseInput* sample=&net->mouse[slot];
            *output=*sample;
            if(consume&GCNLLR_MOUSE_TAKE_AIM)sample->yaw=sample->pitch=0;
            if(consume&GCNLLR_MOUSE_TAKE_VISOR)sample->visor_step=0;
            return true;
        }
        return false;
    }
#endif
    return !(m->controller_overrides&(1u<<port)) &&
        gcnllr_native_gx_keyboard_mouse(port,consume,output);
#else
    (void)native; (void)port; (void)consume; (void)output;
    return false;
#endif
}

enum {
    FUNCTION_EXTERNAL_VECTOR = 0x500u,
    FUNCTION_DECREMENTER_VECTOR = 0x900u,
    FUNCTION_OS_VECTOR_SIZE = 0x98u,
    FUNCTION_OS_CONTEXT_SIZE = 0x1c4u,
    FUNCTION_CHECKED_EXTERNAL = 1u,
    FUNCTION_CHECKED_DECREMENTER = 2u,
    FUNCTION_CHECKED_CACHE_SYNC = 4u,
};

typedef struct GcnNativeInterruptFrame {
    struct GcnNativeInterruptFrame* previous;
    u32 pc, context;
} GcnNativeInterruptFrame;

static _Noreturn void function_leave(GcnNativeMachine*);
static _Noreturn void function_fallback(DrNativeCpu*,u32,u32,DrNativeMiss);
static void function_check_code(DrNativeCpu*,u32);

static _Noreturn void function_unsupported(DrNativeCpu* native, u32 pc, u32 detail) {
    GcnNativeMachine* m=native->host;
    if(m->native_misses<32)fprintf(stderr,"[system-function-native] slow-path pc=%08X detail=%08X\n",pc,detail);
    dr_native_publish_frame(native);
    if(pc==native->instruction_pc && native->instructions)--native->instructions;
    function_fallback(native,pc,pc,DR_NATIVE_MISS_INSTRUCTION);
}

static u8* function_ram(GcnNativeMachine* m, u32 offset, u32 size) {
    if(offset>=m->cpu->ram_size || size>m->cpu->ram_size-offset)
        return NULL;
    u8* bytes=m->cpu->ram+offset;
    return gcn_native_memory_prepare_pointer(m->cpu->ram,m->cpu->ram_size,bytes,size,false)
        ? bytes : NULL;
}

#ifdef GCNLLR_NATIVE_THP_VIDEO
typedef struct GcnThpOutput {
    GcnNativeMachine* machine;
    const u32* addresses;
} GcnThpOutput;

static u8* function_thp_span(GcnNativeMachine* m,u32 address,u32 bytes,bool write) {
    u32 offset;
    u8* ptr=get_ram_ptr(m->cpu,address,bytes,&offset);
    if(!ptr || offset>m->cpu->ram_size || bytes>m->cpu->ram_size-offset ||
       ptr!=m->cpu->ram+offset)return NULL;
    if(!write)return function_ram(m,offset,bytes);
    return image_writing(m,offset,bytes) && dma_memory_written(m,offset,bytes) ? ptr : NULL;
}

static u8* function_thp_plane(void* user,unsigned plane,u32 bytes) {
    GcnThpOutput* output=user;
    return function_thp_span(output->machine,output->addresses[plane],bytes,true);
}

void dr_native_thp_video(DrNativeCpu* native,u32 guest_length) {
    GcnNativeMachine* m=native->host;
    const u8* length=function_thp_span(m,guest_length,4,false);
    if(!length)function_unsupported(native,native->lr-4u,guest_length);
    const u32 bytes=dr_native_read_be(length,4);
    const u8* packet=function_thp_span(m,native->gpr[3],bytes,false);
    if(!packet || !bytes)function_unsupported(native,native->lr-4u,native->gpr[3]);
    if(!m->thp_video)m->thp_video=gcn_thp_video_open();
    GcnThpOutput output={m,native->gpr+4};
    if(!gcn_thp_video_decode(m->thp_video,packet,bytes,function_thp_plane,&output))
        function_unsupported(native,native->lr-4u,native->gpr[3]);
    native->gpr[3]=0;
}
#endif

static void function_resume_landed(DrNativeCpu* native) {
    GcnNativeMachine* m=native->host;
    m->function_resume_ticks+=gcn_frame_now()-m->function_resume_started;
    ++m->function_resume_samples;
    native->resume_landed=NULL;
}

static void function_resume(GcnNativeMachine* m,void* continuation,GcnNativeResumeEvent event) {
    DrNativeCpu* native=&m->function_cpu;
    if(!continuation || native->resume)function_fallback(native,m->cpu->pc,m->cpu->pc,DR_NATIVE_MISS_TARGET);
    ++m->function_resume_events[event];
    if((++m->function_resume_serial&63u)==0) {
        m->function_resume_started=gcn_frame_now();
        native->resume_landed=function_resume_landed;
    }
    native->resume=continuation;
}

#include "function_threads.inc"

static bool function_code_matches(GcnNativeMachine* m, u32 offset, u32 size, u64 expected) {
    const u8* bytes=function_ram(m,offset,size);
    if(!bytes)return false;
    u64 digest=0xcbf29ce484222325ull;
    for(u32 i=0;i<size;++i)digest=(digest^bytes[i])*0x100000001b3ull;
    return digest==expected;
}

static void function_code_written(GcnNativeMachine* m,u32 address,u32 size) {
    if(!size)return;
    if(gcn_native_rel_invalidate_code(m->function_rels,address,size))m->function_code_dirty=true;
    const u32 start=address&0x1fffffffu;
    const u64 end=(u64)start+size;
    if((u64)start<FUNCTION_EXTERNAL_VECTOR+FUNCTION_OS_VECTOR_SIZE && FUNCTION_EXTERNAL_VECTOR<end)
        m->function_vectors&=(u8)~FUNCTION_CHECKED_EXTERNAL;
    if((u64)start<FUNCTION_DECREMENTER_VECTOR+FUNCTION_OS_VECTOR_SIZE && FUNCTION_DECREMENTER_VECTOR<end)
        m->function_vectors&=(u8)~FUNCTION_CHECKED_DECREMENTER;
    if((u64)start<PPC_VECTOR_SYSTEM_CALL+28u && PPC_VECTOR_SYSTEM_CALL<end)
        m->function_vectors&=(u8)~FUNCTION_CHECKED_CACHE_SYNC;
    for(size_t i=0;i<dr_native_dol_code_count;++i) {
        const DrNativeCodeSection* s=dr_native_dol_code+i;
        const u32 base=s->address&0x1fffffffu;
        if((u64)start<(u64)base+s->size && base<end)m->function_code_dirty=true;
    }
}

static bool function_publish_rel(void* user,const GcnNativeRelPublication* batch,u32 count,bool loading) {
    GcnNativeMachine* m=user;
    for(u32 i=0;i<count;++i) {
        const GcnNativeRelPublication* item=batch+i;
        const DrNativeRelCode* code=dr_native_rel_codes[item->section-m->function_rel_sections];
        const u32 start=item->address-GC_RAM_BASE;
        if(!code->bias || !code->entries || !code->entry_count ||
           (start&3u) || start>=m->cpu->ram_size || code->size>m->cpu->ram_size-start ||
           (loading && !item->linked_code) ||
           (!loading && *code->bias!=item->address-code->canonical) ||
           (code->operand_count && (!code->operand_offsets || !code->operands)))return false;
        for(u32 previous=0;previous<i;++previous) {
            const GcnNativeRelPublication* prior=batch+previous;
            if(item->address<prior->address+prior->section->size &&
               prior->address<item->address+code->size)return false;
        }
        u32 last=0;
        for(size_t j=0;j<code->entry_count;++j) {
            const DrNativeEntry* entry=code->entries+j;
            const u32 offset=entry->address-code->canonical;
            if(!entry->run || (offset&3u) || offset>=code->size || (j && offset<=last))return false;
            last=offset;
            const DrNativeFunction current=m->function_entries[(start+offset)/4u];
            if(loading ? (current && current!=entry->run) : (current!=entry->run))return false;
        }
        for(size_t j=0;j<code->operand_count;++j) {
            const u32 offset=code->operand_offsets[j];
            if((offset&3u) || offset>=code->size)return false;
        }
    }
    for(u32 i=0;i<count;++i) {
        const GcnNativeRelPublication* item=batch+i;
        const DrNativeRelCode* code=dr_native_rel_codes[item->section-m->function_rel_sections];
        const u32 start=item->address-GC_RAM_BASE;
        if(loading) {
            *code->bias=item->address-code->canonical;
            for(size_t j=0;j<code->operand_count;++j)
                code->operands[j]=dr_native_read_be(item->linked_code+code->operand_offsets[j],4);
        } else {
            *code->bias=0;
        }
        for(size_t j=0;j<code->entry_count;++j) {
            const DrNativeEntry* entry=code->entries+j;
            m->function_entries[(start+entry->address-code->canonical)/4u]=loading ? entry->run : NULL;
        }
        fprintf(stderr,"[system-function-native-rel] %s id=%u section=%u live=%08X entries=%zu\n",
                loading ? "linked" : "unlinked",code->module_id,code->section,item->address,code->entry_count);
    }
    return true;
}

static void function_rel_transition(DrNativeCpu* native,u32 pc,u32 header,bool loading) {
    GcnNativeMachine* m=native->host;
    const bool recorded=loading ? gcn_native_rel_linked(m->function_rels,header,function_publish_rel,m) :
                                  gcn_native_rel_unlinked(m->function_rels,header,function_publish_rel,m);
    if(!recorded || !gcn_native_rel_refresh(m->function_rels,function_publish_rel,m)) {
        const u8* module=function_ram(m,header&0x1fffffffu,4);
        fprintf(stderr,"[system-function-native-rel] %s rejected id=%u header=%08X\n",
                loading ? "link" : "unlink",module ? dr_native_read_be(module,4) : 0,header);
        function_fallback(native,pc,native->lr&~3u,DR_NATIVE_MISS_CODE);
    }
}

static void function_verify_vector(DrNativeCpu* native, u32 pc, u32 vector, u32 size,
                                   u64 digest, u8 flag) {
    GcnNativeMachine* m=native->host;
    if(!(m->function_vectors&flag)) {
        if(!function_code_matches(m,vector,size,digest))function_fallback(native,pc,vector,DR_NATIVE_MISS_CODE);
        m->function_vectors|=flag;
    }
}

static void function_advance_time(GcnNativeMachine* m,u64 delta) {
    if(delta>UINT64_MAX-m->clock.absolute_cycles)
        function_unsupported(&m->function_cpu,m->cpu->pc,0);
    if(delta) {
        m->clock.absolute_cycles+=delta;
        advance(m->cpu,delta,m);
    }
    if(m->quit || m->failed)function_leave(m);
}

static void function_clock_commit(GcnNativeMachine* m,GcnNativeTimeOrigin origin) {
    const u64 work=m->function_cpu.work;
    if(work<m->function_work)function_unsupported(&m->function_cpu,m->cpu->pc,0);
    const u64 delta=work-m->function_work;
    m->function_work=work;
    if(delta)++m->function_clock_commits[origin];
    function_advance_time(m,delta);
}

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
    GcnNativeMachine* m=native->host;
    ++m->native_misses;
    if(reason==DR_NATIVE_MISS_INSTRUCTION)++m->unsupported_instructions;
    if(m->native_misses<=32)fprintf(stderr,"[system-function-native] interpreter-continuation site=%08X target=%08X reason=%u\n",site,target,(unsigned)reason);
#if GCNLLR_QA_STOP_ON_MISS
    m->failed=true;
#else
    /* Earlier MMIO may already have observed a precharged block. Never rewind
     * device events when the remaining native instructions are abandoned. */
    if(native->work<m->function_work)native->work=m->function_work;
    if(native->work-m->function_work<=UINT64_MAX-m->clock.absolute_cycles)
        function_clock_commit(m,NATIVE_TIME_SERVICE);
    function_publish_state(native,target);
    m->function_fallback_requested=true;
#endif
    function_leave(m);
}

static void function_deliver_interrupt(DrNativeCpu* native, u32 pc) {
    GcnNativeMachine* m=native->host;
    CPUState* cpu=m->cpu;
    const bool external=dol_interrupts_external_pending(&m->interrupts);
    if(external) {
        ++m->external_interrupts;
        m->last_interrupt=dol_interrupts_pi_cause(&m->interrupts)&dol_interrupts_pi_mask(&m->interrupts);
        if(m->last_interrupt&DOL_PI_CAUSE_PE_FINISH)++m->pe_finish_interrupts;
        ppc_take_exception(cpu,0x40u,FUNCTION_EXTERNAL_VECTOR,pc,0);
    } else if(!gcn_native_clock_deliver(&m->clock_registers,cpu)) {
        return;
    }
    const u32 vector=external ? FUNCTION_EXTERNAL_VECTOR : FUNCTION_DECREMENTER_VECTOR;
    if(cpu->pc!=vector || !(cpu->srr1&PPC_MSR_RI))function_fallback(native,pc,cpu->pc,DR_NATIVE_MISS_TARGET);
    function_verify_vector(native,pc,vector,FUNCTION_OS_VECTOR_SIZE,
        external ? 0x7f41ec1c0454b407ull : 0x50dd2883afdb9ef3ull,
        external ? FUNCTION_CHECKED_EXTERNAL : FUNCTION_CHECKED_DECREMENTER);

    /* The installed SDK vectors dispatch the current OSContext through the
     * handler table. Capture the observable register bank and enter the
     * compiled handler directly on the suspended native call stack. */
    const u32 exception=external ? 4u : 8u;
    const u8* low=function_ram(m,0xc0u,0x18u);
    const u8* slot=function_ram(m,0x3000u+exception*4u,4u);
    if(!low || !slot)function_fallback(native,pc,vector,DR_NATIVE_MISS_TARGET);
    const u32 physical=dr_native_read_be(low,4);
    const u32 context_address=dr_native_read_be(low+0x14u,4);
    const u32 handler=dr_native_read_be(slot,4);
    if(!physical || context_address!=(physical|GC_RAM_BASE))
        function_fallback(native,pc,vector,DR_NATIVE_MISS_TARGET);
    u8* context=function_ram(m,physical,FUNCTION_OS_CONTEXT_SIZE);
    if(!context || !image_writing(m,physical,FUNCTION_OS_CONTEXT_SIZE) ||
       !dma_memory_written(m,physical,FUNCTION_OS_CONTEXT_SIZE))
        function_fallback(native,pc,vector,DR_NATIVE_MISS_TARGET);
    for(unsigned i=0;i<32;++i)
        dr_native_write_be(context+i*4u,4,i<14?native->gpr[i]:native->nonvolatile_gpr[i-14]);
    dr_native_write_be(context+0x80u,4,native->cr);
    dr_native_write_be(context+0x84u,4,native->lr);
    dr_native_write_be(context+0x88u,4,native->ctr);
    dr_native_write_be(context+0x8cu,4,native->xer);
    dr_native_write_be(context+0x198u,4,cpu->srr0);
    dr_native_write_be(context+0x19cu,4,cpu->srr1);
    dr_native_write_be(context+0x1a2u,2,dr_native_read_be(context+0x1a2u,2)|2u);
    for(unsigned i=1;i<8;++i)dr_native_write_be(context+0x1a4u+i*4u,4,native->gqr[i]);

    GcnNativeInterruptFrame frame={.previous=m->function_interrupt,.pc=pc,.context=context_address};
    DrNativeFloat floating[sizeof(native->fpr)/sizeof(*native->fpr)];
    memcpy(floating,native->fpr,sizeof(floating));
    DrNativeFloat nonvolatile_floating[18];
    memcpy(nonvolatile_floating,native->nonvolatile_fpr,sizeof nonvolatile_floating);
    const u32 fpscr=native->fpscr;
    m->function_interrupt=&frame;
    cpu->exception=0;
    cpu->msr|=PPC_MSR_IR|PPC_MSR_DR;
    native->gpr[3]=exception;
    native->gpr[4]=context_address;
    native->gpr[5]=handler;
    dr_native_linked(native,pc,handler)(native,m->function_memory.base);
    if(native->resume!=&frame)function_unsupported(native,pc,handler);
    native->resume=NULL;
    if(native->resume_landed)native->resume_landed(native);
    m->function_interrupt=frame.previous;
    memcpy(native->fpr,floating,sizeof(floating));
    memcpy(native->nonvolatile_fpr,nonvolatile_floating,sizeof nonvolatile_floating);
    native->fpscr=fpscr;
}

#ifdef GCNLLR_NATIVE_DEBUG
static void function_debug_pump(DrNativeCpu* native) {
    GcnNativeMachine* m=native->host;
    function_publish_state(native,m->cpu->pc);
    const GcnFramePhase previous=gcn_frame_phase(&m->frame_cost,GCN_FRAME_DEBUG);
    gcn_native_debug_pump(m->debug);
    if(gcn_native_debug_paused(m->debug) && !gcn_native_audio_host_pause()) {
        m->failed=true;
        function_leave(m);
    }
    while(gcn_native_debug_paused(m->debug) && !gcn_native_debug_quit(m->debug)) {
        gcn_native_debug_idle();
        gcn_native_debug_pump(m->debug);
    }
    gcn_frame_phase(&m->frame_cost,previous);
    if(gcn_native_debug_quit(m->debug)) {
        m->quit=true;
        function_leave(m);
    }
}

#endif

float dr_native_netplay_render_aspect(const DrNativeCpu* native) {
#ifdef GCNLLR_RECOMP_NETPLAY
    const GcnNetplay* net=&((const GcnNativeMachine*)native->host)->netplay;
    if(gcn_netplay_active(net))return (float)net->aspect_width/net->aspect_height;
#else
    (void)native;
#endif
    return 0.f;
}

float dr_native_netplay_intro_aspect(const DrNativeCpu* native) {
#ifdef GCNLLR_RECOMP_NETPLAY
    const GcnNativeMachine* m=native->host;
    if(m->netplay_view.trim_lines)return dr_native_netplay_render_aspect(native);
#else
    (void)native;
#endif
    return 0.f;
}

bool dr_native_netplay_view_framing(DrNativeCpu* native,float scale,float anchor_x,float anchor_y) {
#if defined(GCNLLR_RECOMP_NETPLAY) && defined(GCNLLR_NATIVE_RENDERER) && !defined(GCNLLR_SOFTWARE_GRAPHICS)
    GcnNativeMachine* m=native->host;
    if(!gcn_netplay_active(&m->netplay) || m->netplay_view.rows<2)return false;
    if(!gcn_native_graphics_flush_gather(&m->graphics) ||
       !gcnllr_native_gx_view_framing(scale,anchor_x,anchor_y)) {
        m->failed=true;
        function_leave(m);
    }
    return true;
#else
    (void)native;(void)scale;(void)anchor_x;(void)anchor_y;
    return false;
#endif
}

#ifdef GCNLLR_RECOMP_NETPLAY
static u32 netplay_read_word(void* context,u32 address) {
    const GcnNativeMachine* m=context;
    const u32 offset=address-0x80000000u;
    if(offset>=m->cpu->ram_size || (offset&3u) || m->cpu->ram_size-offset<4u)return 0;
    const u8* word=m->cpu->ram+offset;
    if(!gcn_native_memory_prepare_pointer(m->cpu->ram,m->cpu->ram_size,word,4,false))return 0;
    return dr_native_read_be(word,4);
}

static void netplay_observe_overlay(GcnNativeMachine* m,bool begin) {
    u32 width=0,height=0,unused_address,unused_stride,tiles=0;
    const GcnNetplayView view=m->netplay_view;
    if(begin) {
        if(view.rows<2 || !gcn_vi_xfb_info(&unused_address,&width,&height,&unused_stride))return;
        if(m->netplay.count==2)tiles=3u;
        else for(u32 slot=0;slot<m->netplay.count;++slot)tiles|=1u<<m->netplay.ports[slot];
    } else if(!m->netplay_overlay) {
        return;
    }
    if(!gcn_native_graphics_flush_gather(&m->graphics) ||
       !gcnllr_native_gx_overlay_layout(view.columns,view.rows,tiles,width,height,
                                       (float)m->netplay.aspect_width/m->netplay.aspect_height))
        m->failed=true;
    m->netplay_overlay=begin;
}
#endif

#ifdef GCNLLR_NETPLAY_OVERLAY_ENTRY
bool dr_native_scoreboard_draw(const DrNativeCpu* native) {
    return ((const GcnNativeMachine*)native->host)->function_scoreboard_draw;
}

float dr_native_netplay_scoreboard_aspect(const DrNativeCpu* native,bool* grid) {
#ifdef GCNLLR_RECOMP_NETPLAY
    const GcnNativeMachine* m=native->host;
    if(m->netplay_overlay) {
        if(grid)*grid=m->netplay_view.columns==2;
        return dr_native_netplay_render_aspect(native);
    }
#else
    (void)native;(void)grid;
#endif
    return 0.f;
}

void dr_native_netplay_scoreboard_split(DrNativeCpu* native,float split,float shift) {
#ifdef GCNLLR_RECOMP_NETPLAY
    GcnNativeMachine* m=native->host;
    if(m->netplay_overlay &&
       (!gcn_native_graphics_flush_gather(&m->graphics) || !gcnllr_native_gx_overlay_split(split,shift))) {
        m->failed=true;
        function_leave(m);
    }
#else
    (void)native;(void)split;(void)shift;
#endif
}
#endif

#if defined(GCNLLR_NATIVE_DEBUG) || defined(GCNLLR_RECOMP_NETPLAY) || defined(GCNLLR_NETPLAY_OVERLAY_ENTRY)
static void function_observe_entry(DrNativeCpu* native,u32 pc) {
    GcnNativeMachine* m=native->host;
#ifdef GCNLLR_NETPLAY_OVERLAY_ENTRY
    if((pc&~1u)==GCNLLR_NETPLAY_OVERLAY_ENTRY) {
        m->function_scoreboard_draw=(pc&1u)==0;
#ifdef GCNLLR_RECOMP_NETPLAY
        if(gcn_netplay_active(&m->netplay)) {
            netplay_observe_overlay(m,m->function_scoreboard_draw);
            if(m->failed)function_leave(m);
        }
#endif
        return;
    }
#endif
#ifdef GCNLLR_RECOMP_NETPLAY
    if(pc==GCNLLR_NETPLAY_VIEW_ENTRY && gcn_netplay_active(&m->netplay)) {
        m->netplay_view=gcn_netplay_title_view(&m->netplay,netplay_read_word,m,
                                               native->gpr[3],native->gpr[4]);
        m->netplay_view_field=gcn_vi_get_field_count();
    }
#endif
    if(pc!=dr_native_dol_observed_entry)return;
#ifdef GCNLLR_NATIVE_DEBUG
    if(m->function_replay) {
        debug_replay_tick(m);
        if(gcn_native_debug_paused(m->debug) || gcn_native_debug_quit(m->debug)) {
            m->cpu->pc=pc;
            function_clock_commit(m,NATIVE_TIME_REPLAY);
            function_debug_pump(native);
        }
    }
#endif
#ifdef GCNLLR_RECOMP_NETPLAY
    if(gcn_netplay_active(&m->netplay)) {
        /* A title-side input boundary runs outside the nested VI/SI device
         * callbacks, so peer waits can service the window and debugger. */
        netplay_pads(m);
        if(m->failed || m->quit)function_leave(m);
    }
#endif
}
#endif

/* Native work stays in one coordinate across calls and fibers. Advancing
 * an idle device's time does not advance work. A new horizon starts after
 * any native work the service itself ran. */
static u64 function_deadline_after(DrNativeCpu* native,u64 remaining) {
    const u64 distance=remaining<=(u64)INT64_MAX ? remaining : (u64)INT64_MAX;
    if(distance>UINT64_MAX-native->work) {
        GcnNativeMachine* m=native->host;
        function_unsupported(native,m->cpu->pc,0);
    }
    return native->work+distance;
}

static void function_service(DrNativeCpu* native, u32 pc) {
    GcnNativeMachine* m=native->host;
    m->cpu->pc=pc;
    function_clock_commit(m,NATIVE_TIME_SERVICE);
    if((m->cpu->msr&PPC_MSR_EE) && (m->clock_registers.decrementer_pending ||
           dol_interrupts_external_pending(&m->interrupts)))
        function_deliver_interrupt(native,pc);
#ifdef GCNLLR_NATIVE_DEBUG
    const u64 field=gcn_vi_get_field_count();
    if(m->debug && field!=m->function_debug_field) {
        m->function_debug_field=field;
        function_debug_pump(native);
    }
#endif
    function_check_code(native,pc);
    const u64 next=machine_device_deadline(m);
    native->deadline=function_deadline_after(native,next);
}

static void function_wait_timebase(DrNativeCpu* native,u32 pc,u32 target) {
    GcnNativeMachine* m=native->host;
    u32 now=(u32)m->cpu->timebase;
    if(!((now-target)&0x80000000u))return;
    ++m->function_waits;
    function_service(native,pc);
    now=(u32)m->cpu->timebase;
    while((now-target)&0x80000000u) {
        const u64 until_target=(u64)(u32)(target-now)*12u-m->clock_registers.remainder;
        const u64 event=machine_device_deadline(m);
        function_advance_time(m,event<until_target ? (event ? event : 1u) : until_target);
        function_service(native,pc);
        now=(u32)m->cpu->timebase;
    }
}

/* The caller has proved this is a frame slot wait. Other runnable threads use
 * the original SDK scheduling path. Only an idle main thread advances time
 * straight to the next real device event or the existing abort deadline. */
bool dr_native_wait_frame_slot(DrNativeCpu* native,u32 pc,u32 ready_queue,
                              u32 pending_slots,u32 aborted,u64 started) {
    GcnNativeMachine* m=native->host;
    if(m->function_interrupt || !(m->cpu->msr&PPC_MSR_EE))return false;
    const u8* current_context=function_ram(m,0xd4u,4);
    const u8* current_thread=function_ram(m,0xe4u,4);
    if(!current_context || !current_thread || !dr_native_read_be(current_thread,4) ||
       dr_native_read_be(current_context,4)!=dr_native_read_be(current_thread,4))return false;
    const u8* queue=function_ram(m,ready_queue&0x1fffffffu,4);
    const u8* pending=function_ram(m,pending_slots&0x1fffffffu,4);
    const u8* stop=function_ram(m,aborted&0x1fffffffu,1);
    const u8* bus_clock=function_ram(m,0xf8u,4);
    if(!queue || !pending || !stop || !bus_clock)
        function_unsupported(native,pc,pending_slots);
    const u64 abort_ticks=(u64)(dr_native_read_be(bus_clock,4)/4000u)*250u;
    if(!abort_ticks)function_unsupported(native,pc,0xf8u);
    if(dr_native_read_be(queue,4))return false;

    ++m->function_waits;
    function_service(native,pc);
    while(!native->resume && (s32)dr_native_read_be(pending,4)>0 && !*stop) {
        const u64 elapsed=m->cpu->timebase-started;
        if(elapsed>=abort_ticks)return true;
        if(!(m->cpu->msr&PPC_MSR_EE) || dr_native_read_be(queue,4))return false;
        const u64 deadline=machine_device_deadline(m);
        const u64 until_abort=(abort_ticks-elapsed)*12u-m->clock_registers.remainder;
        function_advance_time(m,deadline<until_abort ? (deadline ? deadline : 1u) : until_abort);
        function_service(native,pc);
    }
    return true;
}

static void function_limit_deadline(GcnNativeMachine* m, DrNativeCpu* native) {
    if(native->work>=native->deadline)return;
    const u64 event=machine_device_deadline(m);
    if(event<native->deadline-native->work)native->deadline=native->work+event;
}

static bool function_memory_ready(GcnNativeMachine* m,u32 address,unsigned size,bool writing) {
    const u8* cell=get_ram_ptr(m->cpu,address,size,NULL);
    return !cell || gcn_native_memory_prepare_pointer(
        m->cpu->ram,m->cpu->ram_size,cell,size,writing);
}

static u32 function_read(DrNativeCpu* native, u32 address, unsigned size) {
    GcnNativeMachine* m=native->host;
    const bool device=canonical_io(address)-0xC8000000u<0x08000000u;
    if(device)function_clock_commit(m,NATIVE_TIME_READ);
    if(!function_memory_ready(m,address,size,false))
        function_unsupported(native,native->instruction_pc,address);
    u32 result;
    switch(size) {
    case 1: result=mem_read8(m->cpu,address);break;
    case 2: result=mem_read16(m->cpu,address);break;
    case 4: result=mem_read32(m->cpu,address);break;
    default:function_unsupported(native,native->instruction_pc,address);
    }
    if(device)function_limit_deadline(m,native);
    return result;
}

static void function_write(DrNativeCpu* native, u32 address, unsigned size, u32 value) {
    GcnNativeMachine* m=native->host;
    const u32 io=canonical_io(address);
    if(io-0xCC008000u<0x20u) {
        GcnNativeGraphics* gpu=&m->graphics;
        /* The gather pipe is unobserved while accepting bytes. Publish the
         * clock only when a burst starts pending GPU work or can synchronously
         * submit a full batch. Honor the deadline of newly pending work. */
        const bool pending=gcn_native_graphics_service_needed(gpu);
        const bool complete=gpu->gather_size+size>=32u;
        if(complete && (!pending || gpu->batch_size==sizeof(gpu->batch) ||
           gpu->direct_fifo.ready_size==sizeof(gpu->batch)))
            function_clock_commit(m,NATIVE_TIME_GATHER);
        write_io(m->cpu,io,value,(u8)size);
        if(m->failed)function_unsupported(native,native->instruction_pc,address);
        if(!pending && gcn_native_graphics_service_needed(gpu))
            function_limit_deadline(m,native);
        return;
    }
    if(io-0xC8000000u<0x08000000u)function_clock_commit(m,NATIVE_TIME_WRITE);
    if(!function_memory_ready(m,address,size,true))
        function_unsupported(native,native->instruction_pc,address);
    switch(size) {
    case 1:mem_write8(m->cpu,address,(u8)value);break;
    case 2:mem_write16(m->cpu,address,(u16)value);break;
    case 4:mem_write32(m->cpu,address,value);break;
    default:function_unsupported(native,native->instruction_pc,address);
    }
    if(io-0xC8000000u<0x08000000u)function_limit_deadline(m,native);
}

static u32 function_system(DrNativeCpu* native, u32 pc, DrNativeSystemOp operation,
                           u32 selector, u32 value) {
    GcnNativeMachine* m=native->host;
    const bool in_horizon=native->work<native->deadline;
    const bool timebase_read=(operation==DR_NATIVE_TB_READ || operation==DR_NATIVE_SPR_READ)
        && (selector==268u || selector==269u);
    if(timebase_read && in_horizon) {
        const u64 delta=native->work-m->function_work;
        const u64 timebase=m->cpu->timebase+delta/12u+(delta%12u+m->clock_registers.remainder)/12u;
        return selector==268u ? (u32)timebase : (u32)(timebase>>32);
    }
    const bool decrementer_write=operation==DR_NATIVE_SPR_WRITE && selector==22u;
    const bool clock_access=operation==DR_NATIVE_WAIT_TB_LOW || decrementer_write ||
        (operation==DR_NATIVE_SPR_WRITE && (selector==284u || selector==285u)) ||
        (operation==DR_NATIVE_SPR_READ && selector==22u);
    m->cpu->pc=pc;
    /* Most SPR and cache operations observe host registers or memory only.
     * The horizon already excludes a device event before this instruction. */
    if(!in_horizon || clock_access)
        function_clock_commit(m,NATIVE_TIME_SYSTEM);
    u32 result=0;
    switch(operation) {
    case DR_NATIVE_SPR_READ:result=ppc_mfspr(m->cpu,(u16)selector,pc);break;
    case DR_NATIVE_SPR_WRITE:ppc_mtspr(m->cpu,(u16)selector,value,pc);break;
    case DR_NATIVE_TB_READ:result=ppc_mftb(m->cpu,(u16)selector,pc);break;
    case DR_NATIVE_MSR_READ:result=m->cpu->msr;break;
    case DR_NATIVE_MSR_WRITE:m->cpu->msr=value;break;
    case DR_NATIVE_FENCE:ppc_memory_fence();break;
    case DR_NATIVE_DC_STORE:ppc_cache_control(m->cpu,PPC_CACHE_DCBST,value,pc);break;
    case DR_NATIVE_DC_FLUSH:ppc_cache_control(m->cpu,PPC_CACHE_DCBF,value,pc);break;
    case DR_NATIVE_DC_INVALIDATE:ppc_cache_control(m->cpu,PPC_CACHE_DCBI,value,pc);break;
    case DR_NATIVE_IC_INVALIDATE: {
        const u32 offset=value&0x1fffffffu;
        if(offset-FUNCTION_EXTERNAL_VECTOR<FUNCTION_OS_VECTOR_SIZE)
            m->function_vectors&=(u8)~FUNCTION_CHECKED_EXTERNAL;
        if(offset-FUNCTION_DECREMENTER_VECTOR<FUNCTION_OS_VECTOR_SIZE)
            m->function_vectors&=(u8)~FUNCTION_CHECKED_DECREMENTER;
        if(offset-PPC_VECTOR_SYSTEM_CALL<28u)
            m->function_vectors&=(u8)~FUNCTION_CHECKED_CACHE_SYNC;
        ppc_cache_control(m->cpu,PPC_CACHE_ICBI,value,pc);
        function_check_code(native,pc+4u);
        break;
    }
    case DR_NATIVE_DC_ZERO: {
        const u32 aligned=value&~31u;
        /* A cache-line clear in physical RAM is one host write and one
         * publication. The locked cache has its own address contract. */
        const u32 offset=aligned&0x1fffffffu;
        static const u8 bytes[32];
        const bool mem1=aligned-offset==0x80000000u || aligned-offset==0xC0000000u ||
            (aligned==offset && (m->cpu->msr&PPC_MSR_DR)==0);
        if(mem1 && offset<m->cpu->ram_size && 32u<=m->cpu->ram_size-offset) {
            if(!host_write_ram(m,offset,bytes,32))
                function_unsupported(native,pc,aligned);
        } else if(aligned-0xE0000000u<=sizeof(m->locked_cache)-32u) {
            memset(m->locked_cache+(aligned-0xE0000000u),0,32);
        } else {
            function_unsupported(native,pc,aligned);
        }
        break;
    }
    case DR_NATIVE_LC_ZERO:ppc_dcbz_l(m->cpu,value,pc);break;
    case DR_NATIVE_SYSTEM_CALL: {
        /* The SDK cache synchronization handler temporarily enables address
         * broadcast and fences. Host memory has no conditional broadcast. */
        ppc_system_call_exception(m->cpu,pc);
        const u32 vector=m->cpu->pc;
        if(vector!=PPC_VECTOR_SYSTEM_CALL)function_fallback(native,pc,vector,DR_NATIVE_MISS_TARGET);
        function_verify_vector(native,pc,vector,28u,0xe50fc2ad9661115aull,FUNCTION_CHECKED_CACHE_SYNC);
        const u32 hid0=ppc_mfspr(m->cpu,1008,vector);
        native->gpr[9]=hid0;
        native->gpr[10]=hid0|8u;
        ppc_memory_fence();
        ppc_rfi(m->cpu,vector);
        m->cpu->exception &= ~PPC_EXC_SYSTEM_CALL;
        break;
    }
    case DR_NATIVE_RFI:
        ppc_rfi(m->cpu,pc);
        if(m->cpu->exception)function_fallback(native,pc,m->cpu->pc,DR_NATIVE_MISS_TARGET);
        if(m->function_interrupt && m->cpu->pc==m->function_interrupt->pc &&
           function_context_address(m)==m->function_interrupt->context) {
            function_resume(m,m->function_interrupt,GCN_RESUME_RFI_INTERRUPT);
            return 0;
        }
        if(pc==dr_native_thread_load_rfi && (m->function_thread || m->function_interrupt)) {
            function_thread_switch(native,pc);
            return 0;
        }
        if(m->cpu->pc==(native->lr&~3u))break;
        /* OS memory setup enters a complete MEM1 function in real mode.
         * Other continuations need a dedicated native context binding. */
        if((m->cpu->msr&PPC_MSR_IR)==0 && m->cpu->pc<m->cpu->ram_size)
            result=m->cpu->pc|0x80000000u;
        else
            function_fallback(native,pc,m->cpu->pc,DR_NATIVE_MISS_TARGET);
        break;
    case DR_NATIVE_WAIT_TB_LOW:function_wait_timebase(native,pc,value);break;
    }
    if(m->cpu->exception)function_fallback(native,pc,m->cpu->pc,DR_NATIVE_MISS_TARGET);
    if(m->failed)function_unsupported(native,pc,selector);
    if(decrementer_write)function_limit_deadline(m,native);
    if((m->cpu->msr&PPC_MSR_EE) && (m->clock_registers.decrementer_pending ||
           dol_interrupts_external_pending(&m->interrupts)))
        native->deadline=native->work;
    return result;
}

/* Rebuild only at code-publication boundaries. A changed function loses its
 * entry while unaffected functions remain available, including after fallback. */
static void function_refresh_entries(GcnNativeMachine* m) {
    if(!m->function_entries || !m->function_code_dirty)return;
    m->function_code_dirty=false;
    for(size_t i=0;i<dr_native_dol_count;++i) {
        const DrNativeEntry* entry=dr_native_dol_entries+i;
        const u32 offset=entry->address-GC_RAM_BASE;
        m->function_entries[offset/4u]=function_code_matches(m,offset,entry->size,entry->digest) ? entry->run : NULL;
    }
    if(m->function_rels)(void)gcn_native_rel_refresh(m->function_rels,function_publish_rel,m);
}

static void function_check_code(DrNativeCpu* native,u32 pc) {
    GcnNativeMachine* m=native->host;
    const bool changed=m->function_code_dirty;
    function_refresh_entries(m);
    /* A changed caller may be suspended below an unchanged callee. Drop the
     * entire C stack once, then re-enter only verified bodies from dispatch. */
    if(changed)function_fallback(native,pc,pc,DR_NATIVE_MISS_CODE);
    /* Services may observe an interior PC. Its containing DOL body must still
     * match; calls into REL bodies are guarded by their live linked catalog. */
    size_t low=0,high=dr_native_dol_count;
    while(low<high) {
        const size_t mid=low+(high-low)/2u;
        if(dr_native_dol_entries[mid].address<=pc)low=mid+1u;else high=mid;
    }
    if(low) {
        const DrNativeEntry* entry=dr_native_dol_entries+low-1u;
        if(pc-entry->address<entry->size && !m->function_entries[(entry->address-GC_RAM_BASE)/4u])
            function_fallback(native,pc,pc,DR_NATIVE_MISS_CODE);
    }
}

static void function_enter(DrNativeCpu* native,u32 pc) {
    GcnNativeMachine* m=native->host;
    const bool changed=m->function_code_dirty;
    function_refresh_entries(m);
    if(changed)function_fallback(native,pc,pc,DR_NATIVE_MISS_CODE);
    const u32 offset=(pc&~0x40000000u)-GC_RAM_BASE;
    if((offset&3u) || offset>=m->cpu->ram_size || !m->function_entries[offset/4u])
        function_fallback(native,pc,pc,DR_NATIVE_MISS_CODE);
}

static bool function_can_enter(GcnNativeMachine* m) {
    if(!m->function_entries)return m->cpu->pc==dr_native_dol_entry;
    function_refresh_entries(m);
    const u32 offset=(m->cpu->pc&~0x40000000u)-GC_RAM_BASE;
    return !(offset&3u) && offset<m->cpu->ram_size && m->function_entries[offset/4u];
}

static bool function_cpu_run(GcnNativeMachine* m) {
    if(!m->function_entries) {
    const u32 base=0x80000000u;
    DrNativeFunction* linked=calloc(m->cpu->ram_size/4u,sizeof(*linked));
    if(!linked)return false;
    bool valid=true;
    for(size_t i=0;i<dr_native_dol_count;i++) {
        const DrNativeEntry* entry=&dr_native_dol_entries[i];
        const u32 offset=entry->address-base;
        if((offset&3u) || offset>=m->cpu->ram_size || !entry->run || !entry->size ||
           entry->size>m->cpu->ram_size-offset || !entry->digest || linked[offset/4u] ||
           (i && dr_native_dol_entries[i-1].address>=entry->address)) {
            valid=false;
            break;
        }
        linked[offset/4u]=entry->run;
    }
    const u32 offset=dr_native_dol_entry-base;
    if(!valid || offset>=m->cpu->ram_size || (offset&3u) || !linked[offset/4u]) {
        fprintf(stderr,"[system-function-native] invalid compiled DOL entry catalog\n");
        free(linked);
        return false;
    }
    GcnNativeRelSection* sections=NULL;
    GcnNativeRelCatalog catalog={.abi=GCN_NATIVE_REL_ABI};
    if(dr_native_rel_code_count) {
        if(dr_native_rel_code_count>UINT32_MAX ||
           !(sections=calloc(dr_native_rel_code_count,sizeof(*sections)))) {
            free(linked);
            return false;
        }
        for(size_t i=0;i<dr_native_rel_code_count;++i) {
            const DrNativeRelCode* code=dr_native_rel_codes[i];
            sections[i]=(GcnNativeRelSection){code->module_id,code->section,code->canonical,
                code->size,code->words,code->masks};
        }
        catalog.count=(u32)dr_native_rel_code_count;
        catalog.sections=sections;
        m->function_rels=gcn_native_rel_create(m->cpu,&catalog);
        if(!m->function_rels) {free(sections);free(linked);return false;}
    }
    m->function_rel_sections=sections;
    m->function_entries=linked;
    /* Producer-owned ranges stay live until the CPU exits. A sample outside
     * the ranges can use backing RAM without dispatching through GX. */
    m->function_cpu=(DrNativeCpu){.linked=linked,.service=function_service,
        .mem1=m->cpu->ram,
        .mem1_size=g_ppc_guest_aliases_overlap_mem1 ? 0u : m->cpu->ram_size,
        .memory_pages=gcnllr_memory_pages,
        .mem1_page_ranges=m->graphics.resident_bounds,
        .mem1_page_range_flag=m->graphics.resident_bounds ? GCN_RESIDENT_PAGE_FLAG : 0u,
#if GCNLLR_GX_ONE_COPY
        .mem1_shared_range=&m->graphics.direct_fifo.memory_range,
        .mem1_shared_range_flag=GCN_GX_FIFO_PAGE_FLAG,
#endif
        .direct_stores=!g_mem_write_journal && !m->cpu->reserve_valid,
        .read=function_read,.write=function_write,.system=function_system,
        .thread_save=function_thread_save,.rel_transition=function_rel_transition,.gqr=m->cpu->gqr,
        .unsupported=function_unsupported,.host=m,.fallback=function_fallback,.enter=function_enter};
#ifdef GCNLLR_NATIVE_DEBUG
    if(m->function_replay)m->function_cpu.observe_entry=function_observe_entry;
#endif
#ifdef GCNLLR_NETPLAY_OVERLAY_ENTRY
    if(m->pixel_aspect_address)m->function_cpu.observe_entry=function_observe_entry;
#endif
#ifdef GCNLLR_RECOMP_NETPLAY
    if(gcn_netplay_active(&m->netplay))m->function_cpu.observe_entry=function_observe_entry;
#endif
    m->function_code_dirty=true;
    }
    const u32 offset=((m->cpu->pc&~0x40000000u)-GC_RAM_BASE)/4u;
    m->function_cpu.work=m->function_work;
    m->function_cpu.deadline=m->function_work;
    m->function_cpu.resume=NULL;m->function_cpu.frame=NULL;
    m->function_cpu.direct_stores=!g_mem_write_journal && !m->cpu->reserve_valid;
    m->function_fallback_requested=false;
    memcpy(m->function_cpu.gpr,m->cpu->gpr,sizeof(m->function_cpu.gpr));
    memcpy(m->function_cpu.nonvolatile_gpr,m->cpu->gpr+14,sizeof m->function_cpu.nonvolatile_gpr);
    m->function_cpu.lr=m->cpu->lr;m->function_cpu.ctr=m->cpu->ctr;
    m->function_cpu.cr=m->cpu->cr;m->function_cpu.xer=m->cpu->xer;
    m->function_cpu.fpscr=m->cpu->fpscr;
    for(unsigned i=0;i<32;++i) {
        DrNativeFloat* f=i<14?m->function_cpu.fpr+i:m->function_cpu.nonvolatile_fpr+i-14;
        f->lane[0]=m->cpu->fpr[i];f->lane[1]=m->cpu->ps1[i];
    }
    function_refresh_entries(m);
    if(offset>=m->cpu->ram_size/4u || !m->function_entries[offset]) {
        ++m->native_misses;m->function_fallback_requested=true;
        begin_title_presentation(m);
        return true;
    }
    m->function_running=true;
    begin_title_presentation(m);
#if !GCNLLR_NATIVE_VIDEO_READS
    gcn_vi_set_si_poll_schedule(&m->video,&m->peripherals.si.next_poll_halfline);
#if GCNLLR_INDEPENDENT_SERVICES
    gcn_domains_changed(&m->domains,GCN_DOMAIN_VIDEO);
#endif
#endif
    if(++m->function_entries_run<=32)
        fprintf(stderr,"[system-function-native] verified entry pc=%08X native-entries=%llu\n",
            m->cpu->pc,(unsigned long long)m->function_entries_run);
    const GcnFramePhase previous=gcn_frame_phase(&m->frame_cost,GCN_FRAME_GUEST);
    if(setjmp(m->function_exit)==0) {
        ++m->native_dispatches;
        m->function_entries[offset](&m->function_cpu,m->function_memory.base);
        if(m->function_cpu.resume)function_unsupported(&m->function_cpu,m->cpu->pc,0);
        function_clock_commit(m,NATIVE_TIME_SHUTDOWN);
        function_publish_state(&m->function_cpu,m->function_cpu.lr&~3u);
    }
    gcn_frame_phase(&m->frame_cost,previous);
    m->function_running=false;
    function_threads_close(m);
    m->function_interrupt=NULL;
    m->function_cpu.frame=NULL;
    return !m->failed;
}

static void function_cpu_close(GcnNativeMachine* m) {
    const GcnNativeRelStats rel=gcn_native_rel_stats(m->function_rels);
    fprintf(stderr,"[system-function-clock] service=%llu read=%llu write=%llu gather=%llu system=%llu replay=%llu shutdown=%llu\n",
            (unsigned long long)m->function_clock_commits[NATIVE_TIME_SERVICE],
            (unsigned long long)m->function_clock_commits[NATIVE_TIME_READ],
            (unsigned long long)m->function_clock_commits[NATIVE_TIME_WRITE],
            (unsigned long long)m->function_clock_commits[NATIVE_TIME_GATHER],
            (unsigned long long)m->function_clock_commits[NATIVE_TIME_SYSTEM],
            (unsigned long long)m->function_clock_commits[NATIVE_TIME_REPLAY],
            (unsigned long long)m->function_clock_commits[NATIVE_TIME_SHUTDOWN]);
    fprintf(stderr,"[system-function-native] external=%llu decrementer=%llu rel-bindings=%llu rel-verifications=%llu waits=%llu switches=%llu\n",
            (unsigned long long)m->external_interrupts,(unsigned long long)m->clock_registers.deliveries,
            (unsigned long long)rel.bindings,(unsigned long long)rel.verifications,
            (unsigned long long)m->function_waits,(unsigned long long)m->function_switches);
    fprintf(stderr,"[system-function-resume] saves=%llu rfi_interrupt=%llu self_saved=%llu self_interrupt=%llu after_fiber_switch=%llu foreign_interrupt=%llu\n",
            (unsigned long long)m->function_resume_events[GCN_RESUME_THREAD_SAVE],
            (unsigned long long)m->function_resume_events[GCN_RESUME_RFI_INTERRUPT],
            (unsigned long long)m->function_resume_events[GCN_RESUME_SELF_SAVED],
            (unsigned long long)m->function_resume_events[GCN_RESUME_SELF_INTERRUPT],
            (unsigned long long)m->function_resume_events[GCN_RESUME_AFTER_FIBER_SWITCH],
            (unsigned long long)m->function_resume_events[GCN_RESUME_FOREIGN_INTERRUPT]);
    for(unsigned i=0;i<sizeof(m->function_save_callers)/sizeof(m->function_save_callers[0]);i++) {
        if(m->function_save_callers[i].samples)
            fprintf(stderr,"[system-native-thread-save] caller=%08X parent=%08X samples=%llu period=4096\n",
                m->function_save_callers[i].caller,m->function_save_callers[i].parent,
                (unsigned long long)m->function_save_callers[i].samples);
    }
    gcn_native_rel_destroy(m->function_rels);
    m->function_rels=NULL;
    free((void*)m->function_rel_sections);
    free(m->function_entries);
    m->function_rel_sections=NULL;
    m->function_entries=NULL;
}
