/* SPDX-License-Identifier: GPL-3.0-or-later */
#include <math.h>
extern const u8* dr_native_mem1_read_span(const DrNativeCpu*,u32,unsigned);
extern const DrNativeEntry dr_native_dol_entries[];
extern const size_t dr_native_dol_count;
extern const u32 dr_native_dol_entry;
extern const u32 dr_native_dol_observed_entry;
extern const u32 dr_native_thread_load_rfi;
extern const DrNativeCodeSection dr_native_dol_code[];
extern const size_t dr_native_dol_code_count;
extern const DrNativeRelCode* const dr_native_rel_codes[];
extern const size_t dr_native_rel_code_count;
static bool keyboard_mouse_source(DrNativeCpu* native,u32 port,u32 consume,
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
/* Title code reads keyboard/mouse at guest-defined points; each read is one
 * K admission, recorded on change and replaced during session playback. */
bool gcn_native_keyboard_mouse(DrNativeCpu* native,u32 port,u32 consume,
                               GcnllrKeyboardMouseInput* output) {
    bool present=keyboard_mouse_source(native,port,consume,output);
    if(!gcn_session_active())return present;
    GcnSessionMouse sample={0};
    if(present)sample=(GcnSessionMouse){output->yaw,output->pitch,output->strafe,output->visor_step,output->lock_on};
    GcnNativeMachine* m=native->host;
    if(!gcn_session_mouse(gcn_vi_get_field_count(),port,&present,&sample))session_stop_machine(m);
    if(present)*output=(GcnllrKeyboardMouseInput){sample.yaw,sample.pitch,sample.strafe,sample.visor_step,sample.lock_on};
    return present;
}

enum {
    FUNCTION_EXTERNAL_VECTOR = 0x500u,
    FUNCTION_DECREMENTER_VECTOR = 0x900u,
    FUNCTION_OS_VECTOR_SIZE = 0x98u,
    FUNCTION_OS_CONTEXT_SIZE = 0x1c4u,
    FUNCTION_CHECKED_EXTERNAL = 1u,
    FUNCTION_CHECKED_DECREMENTER = 2u,
    FUNCTION_CHECKED_CACHE_SYNC = 4u,
    FUNCTION_CHECKED_FP = 8u,
    FUNCTION_FP_VECTOR = 0x800u,
    FUNCTION_FP_EXCEPTION = 7u,
};

typedef struct GcnNativeInterruptFrame {
    struct GcnNativeInterruptFrame* previous;
    u32 pc, context;
} GcnNativeInterruptFrame;

static _Noreturn void function_leave(GcnNativeMachine*);
static void function_ui_view(DrNativeCpu*,float,float);
static void function_copy_view(DrNativeCpu*,float,float);
static _Noreturn void function_fallback(DrNativeCpu*,u32,u32,DrNativeMiss);
static _Noreturn void function_restart(DrNativeCpu*,u32,u32);
static void function_check_code(DrNativeCpu*,u32);
static void function_refresh_entries(GcnNativeMachine*);
static void function_update_enter(GcnNativeMachine*);

/* Return a build-only producer to the normal host teardown path. Calling
 * exit on a guest fiber would strand renderer and audio worker cleanup. */
_Noreturn void gcn_finish_boot_rel(DrNativeCpu* native, bool success) {
    GcnNativeMachine* m=native->host;
    m->failed=!success;
    m->quit=true;
    function_leave(m);
}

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

/* Call-return continuation points. A set bit names a MEM1 word after a guest
 * call in a catalog body; whether it may be entered is decided by the
 * containing body's live, verified entry. */
static void function_points_mark(GcnNativeMachine* m,const DrNativeContinuations* set,u32 bias,bool on) {
    if(!m->function_points || !set)return;
    for(size_t i=0;i<set->count;++i) {
        const u32 offset=set->points[i]+bias-GC_RAM_BASE;
        if((offset&3u) || offset>=m->cpu->ram_size)continue;
        u32* word=&m->function_points[offset>>7];
        const u32 bit=1u<<((offset>>2)&31u);
        *word=on ? *word|bit : *word&~bit;
    }
}

static bool function_has_point(const DrNativeContinuations* set,u32 canonical) {
    size_t low=0,high=set->count;
    while(low<high) {
        const size_t mid=low+(high-low)/2u;
        if(set->points[mid]<canonical)low=mid+1u;else high=mid;
    }
    return low<set->count && set->points[low]==canonical;
}

static const DrNativeEntry* function_containing(const DrNativeEntry* entries,size_t count,u32 address) {
    size_t low=0,high=count;
    while(low<high) {
        const size_t mid=low+(high-low)/2u;
        if(entries[mid].address<=address)low=mid+1u;else high=mid;
    }
    if(!low)return NULL;
    const DrNativeEntry* entry=entries+low-1u;
    return address-entry->address<entry->size ? entry : NULL;
}

/* The native body for a guest PC: a verified entry, or the continuation of a
 * verified body at one of its call-return points (*continue_pc nonzero). */
static DrNativeFunction function_native_at(GcnNativeMachine* m,u32 pc,u32* continue_pc) {
    if(continue_pc)*continue_pc=0;
    const u32 offset=(pc&~0x40000000u)-GC_RAM_BASE;
    if(!m->function_entries || (offset&3u) || offset>=m->cpu->ram_size)return NULL;
    if(m->function_entries[offset/4u])return m->function_entries[offset/4u];
    if(!m->function_points || !(m->function_points[offset>>7]&(1u<<((offset>>2)&31u))))return NULL;
    const u32 address=offset+GC_RAM_BASE;
    const DrNativeEntry* entry=function_containing(dr_native_dol_entries,dr_native_dol_count,address);
    if(entry) {
        if(!m->function_entries[(entry->address-GC_RAM_BASE)/4u] || !entry->continuations ||
           !entry->continuations->run || !function_has_point(entry->continuations,address))return NULL;
        if(continue_pc)*continue_pc=address;
        return entry->continuations->run;
    }
    for(size_t i=0;i<dr_native_rel_code_count;++i) {
        const DrNativeRelCode* code=dr_native_rel_codes[i];
        const u32 bias=code->bias ? *code->bias : 0u;
        if(!bias || address-(code->canonical+bias)>=code->size)continue;
        const u32 canonical=address-bias;
        entry=function_containing(code->entries,code->entry_count,canonical);
        if(!entry || m->function_entries[(entry->address+bias-GC_RAM_BASE)/4u]!=entry->run ||
           !entry->continuations || !entry->continuations->run ||
           !function_has_point(entry->continuations,canonical))return NULL;
        if(continue_pc)*continue_pc=address; /* the body maps its live PC to canonical */
        return entry->continuations->run;
    }
    return NULL;
}

/* Run native code from `pc` until a return target has no native body. A
 * return into a call-return point of a verified body continues natively
 * there, so a caller left by an earlier miss, restart or interpreted stretch
 * is native again from the call that returns into it. */
static u32 function_run_native(GcnNativeMachine* m,u32 pc) {
    DrNativeCpu* native=&m->function_cpu;
    for(;;) {
        if(m->function_code_dirty) {
            /* As at a function entry: drop every suspended stack once. */
            function_refresh_entries(m);
            function_fallback(native,pc,pc,DR_NATIVE_MISS_CODE);
        }
        u32 start;
        const DrNativeFunction run=function_native_at(m,pc,&start);
        if(!run)return pc;
        if(start)++m->function_continuations;
        ++m->native_dispatches;
        native->continue_pc=start;
        run(native,m->function_memory.base);
        if(native->resume)function_unsupported(native,pc,0);
        pc=native->lr&~3u;
    }
}

#include "function_floating.inc"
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
    /* The FP-unavailable stub is accepted as the verified stub pair's copy. */
    if((u64)start<FUNCTION_EXTERNAL_VECTOR+FUNCTION_OS_VECTOR_SIZE && FUNCTION_EXTERNAL_VECTOR<end)
        m->function_vectors&=(u8)~(FUNCTION_CHECKED_EXTERNAL|FUNCTION_CHECKED_FP);
    if((u64)start<FUNCTION_DECREMENTER_VECTOR+FUNCTION_OS_VECTOR_SIZE && FUNCTION_DECREMENTER_VECTOR<end)
        m->function_vectors&=(u8)~(FUNCTION_CHECKED_DECREMENTER|FUNCTION_CHECKED_FP);
    if((u64)start<FUNCTION_FP_VECTOR+FUNCTION_OS_VECTOR_SIZE && FUNCTION_FP_VECTOR<end)
        m->function_vectors&=(u8)~FUNCTION_CHECKED_FP;
    if((u64)start<PPC_VECTOR_SYSTEM_CALL+28u && PPC_VECTOR_SYSTEM_CALL<end)
        m->function_vectors&=(u8)~FUNCTION_CHECKED_CACHE_SYNC;
    for(size_t i=0;i<dr_native_dol_code_count;++i) {
        const DrNativeCodeSection* s=dr_native_dol_code+i;
        const u32 base=s->address&0x1fffffffu;
        if((u64)start<(u64)base+s->size && base<end)m->function_code_dirty=true;
    }
    if(m->function_code_dirty)function_update_enter(m);
}

static bool function_publish_rel(void* user,const GcnNativeRelPublication* batch,u32 count,bool loading) {
    GcnNativeMachine* m=user;
    for(u32 i=0;i<count;++i) {
        const GcnNativeRelPublication* item=batch+i;
        const size_t index=(size_t)(item->section-m->function_rel_sections);
        const DrNativeRelCode* code=dr_native_rel_codes[index];
        const bool withdrawn=m->function_rel_withdrawn && m->function_rel_withdrawn[index];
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
            if(loading ? (current && current!=entry->run) :
                         (current!=entry->run && !(withdrawn && !current)))return false;
        }
        for(size_t j=0;j<code->operand_count;++j) {
            const u32 offset=code->operand_offsets[j];
            if((offset&3u) || offset>=code->size)return false;
        }
    }
    for(u32 i=0;i<count;++i) {
        const GcnNativeRelPublication* item=batch+i;
        const size_t index=(size_t)(item->section-m->function_rel_sections);
        const DrNativeRelCode* code=dr_native_rel_codes[index];
        const u32 start=item->address-GC_RAM_BASE;
        if(m->function_rel_withdrawn && m->function_rel_withdrawn[index]) {
            m->function_rel_withdrawn[index]=0;
            --m->function_withdrawn_rel;
        }
        if(loading) {
            *code->bias=item->address-code->canonical;
            for(size_t j=0;j<code->operand_count;++j)
                code->operands[j]=dr_native_read_be(item->linked_code+code->operand_offsets[j],4);
        } else {
            *code->bias=0;
        }
        const u32 bias=item->address-code->canonical;
        for(size_t j=0;j<code->entry_count;++j) {
            const DrNativeEntry* entry=code->entries+j;
            m->function_entries[(start+entry->address-code->canonical)/4u]=loading ? entry->run : NULL;
            function_points_mark(m,entry->continuations,bias,loading);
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

/* SDK copies this stub to each vector. The exception number and the address
 * of its nonrecoverable handler vary between linked executables. The native
 * delivery below owns only recoverable exceptions; all other instructions,
 * including the context layout and handler-table dispatch, must match. */
static bool function_sdk_vector(GcnNativeMachine* m,u32 vector,u32 exception) {
    const u8* code=function_ram(m,vector,FUNCTION_OS_VECTOR_SIZE);
    if(!code || dr_native_read_be(code+0x68u,4)!=(0x38600000u|exception))return false;
    u64 digest=0xcbf29ce484222325ull;
    for(u32 i=0;i<FUNCTION_OS_VECTOR_SIZE;++i) {
        const bool operand=(i>=0x6au && i<0x6cu) || (i>=0x7au && i<0x7cu) ||
                           (i>=0x7eu && i<0x80u);
        digest=(digest^(operand ? 0u : code[i]))*0x100000001b3ull;
    }
    return digest==0x65096ac1e52e226cull;
}

static void function_verify_vector(DrNativeCpu* native, u32 pc, u32 vector, u32 size,
                                   u64 digest, u8 flag) {
    GcnNativeMachine* m=native->host;
    if(!(m->function_vectors&flag)) {
        const u32 exception=vector==FUNCTION_EXTERNAL_VECTOR ? 4u : 8u;
        const bool sdk=size==FUNCTION_OS_VECTOR_SIZE &&
            (vector==FUNCTION_EXTERNAL_VECTOR || vector==FUNCTION_DECREMENTER_VECTOR) &&
            function_sdk_vector(m,vector,exception);
        if(!sdk && !function_code_matches(m,vector,size,digest))function_fallback(native,pc,vector,DR_NATIVE_MISS_CODE);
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

#include "function_continuation.inc"

/* The SDK exception stub saves the interrupted registers in the current
 * OSContext before it dispatches through the handler table. */
static void function_store_context(const DrNativeCpu* native,const CPUState* cpu,u8* context) {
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
}

/* The SDK installs one exception stub at every vector and patches only its
 * exception number. Accept the FP-unavailable copy as the verified
 * external/decrementer stub with exception number 7 and nothing else changed. */
static bool function_verify_fp_vector(GcnNativeMachine* m) {
    if(m->function_vectors&FUNCTION_CHECKED_FP)return true;
    if(!(function_sdk_vector(m,FUNCTION_EXTERNAL_VECTOR,4u) &&
         function_sdk_vector(m,FUNCTION_DECREMENTER_VECTOR,8u)) &&
       (!function_code_matches(m,FUNCTION_EXTERNAL_VECTOR,FUNCTION_OS_VECTOR_SIZE,0x7f41ec1c0454b407ull) ||
        !function_code_matches(m,FUNCTION_DECREMENTER_VECTOR,FUNCTION_OS_VECTOR_SIZE,0x50dd2883afdb9ef3ull)))
        return false;
    const u8* external=function_ram(m,FUNCTION_EXTERNAL_VECTOR,FUNCTION_OS_VECTOR_SIZE);
    const u8* decrementer=function_ram(m,FUNCTION_DECREMENTER_VECTOR,FUNCTION_OS_VECTOR_SIZE);
    const u8* floating=function_ram(m,FUNCTION_FP_VECTOR,FUNCTION_OS_VECTOR_SIZE);
    if(!external || !decrementer || !floating)return false;
    unsigned numbers=0;
    for(u32 i=0;i<FUNCTION_OS_VECTOR_SIZE;i+=4u) {
        const u32 a=dr_native_read_be(external+i,4),d=dr_native_read_be(decrementer+i,4);
        const u32 f=dr_native_read_be(floating+i,4);
        if(a==d) {
            if(f!=a)return false;
            continue;
        }
        if((a&0xffff0000u)!=(d&0xffff0000u) || (a&0xffffu)!=4u || (d&0xffffu)!=8u ||
           f!=((a&0xffff0000u)|FUNCTION_FP_EXCEPTION))return false;
        ++numbers;
    }
    if(numbers!=1u)return false;
    m->function_vectors|=FUNCTION_CHECKED_FP;
    return true;
}

/* Deliver the guest's lazy FP-unavailable exception natively. The SDK
 * handler switches the FPU owner and returns to the faulting instruction,
 * which the generated body then executes with FP enabled. Any precondition
 * that does not hold leaves the CPU unchanged and the body continues on the
 * interpreter, which takes the same trap. */
static bool function_fp_unavailable(DrNativeCpu* native,u32 pc) {
    GcnNativeMachine* m=native->host;
    CPUState* cpu=m->cpu;
    if(native->resume || !(cpu->msr&PPC_MSR_RI) || !function_verify_fp_vector(m))return false;
    const u8* low=function_ram(m,0xc0u,0x18u);
    const u8* slot=function_ram(m,0x3000u+FUNCTION_FP_EXCEPTION*4u,4u);
    if(!low || !slot)return false;
    const u32 physical=dr_native_read_be(low,4);
    const u32 context_address=dr_native_read_be(low+0x14u,4);
    const u32 handler=dr_native_read_be(slot,4);
    u32 interior;
    if(!physical || context_address!=(physical|GC_RAM_BASE) ||
       !function_native_at(m,handler,&interior) || interior)return false;
    u8* context=function_ram(m,physical,FUNCTION_OS_CONTEXT_SIZE);
    if(!context)return false;
    const u32 old_pc=cpu->pc,old_msr=cpu->msr,old_srr0=cpu->srr0,old_srr1=cpu->srr1,old_exception=cpu->exception;
    ppc_take_exception(cpu,PPC_EXC_FP_UNAVAILABLE,FUNCTION_FP_VECTOR,pc,0);
    if(cpu->pc!=FUNCTION_FP_VECTOR || !image_writing(m,physical,FUNCTION_OS_CONTEXT_SIZE) ||
       !dma_memory_written(m,physical,FUNCTION_OS_CONTEXT_SIZE)) {
        cpu->pc=old_pc;cpu->msr=old_msr;cpu->srr0=old_srr0;cpu->srr1=old_srr1;cpu->exception=old_exception;
        return false;
    }
    function_store_context(native,cpu,context);
    ++m->function_fp_deliveries;
    GCN_DEV(dev_exception(m,GCN_EXCEPTION_NATIVE_DELIVERY,FUNCTION_FP_VECTOR,native->gpr[1],native->gpr[3],native->lr));
    GcnNativeInterruptFrame frame={.previous=m->function_interrupt,.pc=pc,.context=context_address};
    m->function_interrupt=&frame;
    cpu->exception&=~PPC_EXC_FP_UNAVAILABLE;
    cpu->msr|=PPC_MSR_IR|PPC_MSR_DR;
    native->gpr[3]=FUNCTION_FP_EXCEPTION;
    native->gpr[4]=context_address;
    native->gpr[5]=handler;
    DrNativeFrame* interrupted_frame=native->frame;
    native->frame=NULL;
    dr_native_linked(native,pc,handler)(native,m->function_memory.base);
    if(native->resume!=&frame)function_unsupported(native,pc,handler);
    native->resume=NULL;
    if(native->resume_landed)native->resume_landed(native);
    m->function_interrupt=frame.previous;
    /* The handler loaded this context's FP bank; keep it. */
    native->frame=interrupted_frame;
    return true;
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
    if(cpu->pc!=vector || !(cpu->srr1&PPC_MSR_RI)) {
        GCN_DEV(dev_exception(m,GCN_EXCEPTION_RI_FALLBACK,cpu->pc,native->gpr[1],native->gpr[3],native->lr));
        function_fallback(native,pc,cpu->pc,DR_NATIVE_MISS_TARGET);
    }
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
    function_store_context(native,cpu,context);

    GCN_DEV(dev_exception(m,GCN_EXCEPTION_NATIVE_DELIVERY,vector,native->gpr[1],native->gpr[3],native->lr));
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
    DrNativeFrame* interrupted_frame=native->frame;
    native->frame=NULL; /* Host-installed handler arguments now own the bank. */
    dr_native_linked(native,pc,handler)(native,m->function_memory.base);
    if(native->resume!=&frame)function_unsupported(native,pc,handler);
    native->resume=NULL;
    if(native->resume_landed)native->resume_landed(native);
    m->function_interrupt=frame.previous;
    const u8* owner=function_ram(m,0xd8u,4u);
    function_floating_interrupt_return(native,floating,nonvolatile_floating,fpscr,
        owner ? dr_native_read_be(owner,4) : 0u,context_address);
    native->frame=interrupted_frame;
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
        if(gcn_recompcore_linked(m->firmware) && !service_review_pause(m))function_leave(m);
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

/* Presentation scopes leave the guest's matrices and UI animation untouched.
 * UINT32_MAX is the identity/no-scope token. Restore in reverse draw order. */
static void function_ui_view(DrNativeCpu* native,float scale,float anchor) {
#if defined(GCNLLR_NATIVE_RENDERER) && !defined(GCNLLR_SOFTWARE_GRAPHICS)
    GcnNativeMachine* m=native->host;
    if(m->ui_view_scale==scale && m->ui_view_anchor==anchor)return;
    if(!gcn_native_graphics_ui_view(&m->graphics,scale,anchor)) {
        m->failed=true;function_leave(m);
    }
    m->ui_view_scale=scale;m->ui_view_anchor=anchor;
#else
    (void)native;(void)scale;(void)anchor;
#endif
}

void dr_native_handheld_begin(DrNativeCpu* cpu,u32 port) {
#ifdef GCNLLR_GBA_LINK
    GcnNativeMachine* m=cpu->host;
    gba_host_begin_objects(m->handhelds,port);
#else
    (void)cpu;(void)port;
#endif
}

void dr_native_handheld_object(DrNativeCpu* cpu,u32 port,int x,int y,u32 bank,u32 frame,u32 parts,u32 priority) {
#ifdef GCNLLR_GBA_LINK
    GcnNativeMachine* m=cpu->host;
    gba_host_add_object(m->handhelds,port,x,y,bank,frame,parts,priority);
#else
    (void)cpu;(void)port;(void)x;(void)y;(void)bank;(void)frame;(void)parts;(void)priority;
#endif
}

void dr_native_handheld_end(DrNativeCpu* cpu,u32 port) {
#ifdef GCNLLR_GBA_LINK
    GcnNativeMachine* m=cpu->host;
    gba_host_end_objects(m->handhelds,port);
#else
    (void)cpu;(void)port;
#endif
}

#include "gcnllr/native_gba.h"

// A title may request one socket when its connection dialog starts polling.
// No timers or screen scraping. Unconfigured sockets remain untouched.
bool dr_native_gba_power(DrNativeCpu* native,u32 port,bool on) {
#ifdef GCNLLR_GCMB
    GcnNativeMachine* m=native->host;
    if(port>=GCN_SI_CHANNELS || !(m->cartridge_ports&(1u<<port)))return false;
    const u32 bit=1u<<port;
    if(on) {
        if(m->peripherals.devices.ports&bit)return false;
        // The SDK retains the previous device type on a polled socket.
        // Tell the title to release that channel before its next probe.
        const bool polled=(GCNLLR_GBA_PAD_PORTS&bit) && (m->peripherals.si.poll&(0x80u>>port));
        gcn_si_set_port(&m->peripherals.si,port,NULL);
        m->peripherals.devices.ports|=bit;
        return polled;
    }
    if(m->peripherals.devices.ports&bit) {
        if(!gba_host_power_off(m->handhelds,port)){m->failed=true;return false;}
        m->peripherals.devices.ports&=~bit;
    }
#else
    (void)native;(void)port;(void)on;
#endif
    return false;
}

void dr_native_ui_view_artwork(float fraction) {
#if defined(GCNLLR_NATIVE_RENDERER) && !defined(GCNLLR_SOFTWARE_GRAPHICS)
    gcnllr_native_gx_artwork_bounds(fraction > 0.f ? fraction : 0.f);
#else
    (void)fraction;
#endif
}

void dr_native_ui_view_fit(float fraction) {
#if defined(GCNLLR_NATIVE_RENDERER) && !defined(GCNLLR_SOFTWARE_GRAPHICS)
    gcnllr_native_gx_artwork_bounds(fraction > 0.f ? -fraction : 0.f);
#else
    (void)fraction;
#endif
}

void dr_native_ui_view_layout(DrNativeCpu* native,u32 columns,u32 rows,u32 views) {
    GcnNativeMachine* m=native->host;
    m->camera_columns=columns;m->camera_rows=rows;m->camera_count=views;
    m->camera_field=gcn_vi_get_field_count();
}

u32 dr_native_ui_view_begin(DrNativeCpu* native,float pixel_aspect,float anchor) {
    GcnNativeMachine* m=native->host;
    if(pixel_aspect==1.f && !m->ui_view_depth)return UINT32_MAX;
    if(!isfinite(pixel_aspect) || pixel_aspect<=0.f || !isfinite(anchor) || m->ui_view_depth>=64u)
        function_unsupported(native,native->instruction_pc,m->ui_view_depth);
    if(!m->ui_view_ready){m->ui_view_scale=1.f;m->ui_view_anchor=0.f;m->ui_view_ready=true;}
    const u32 token=m->ui_view_depth++;
    m->ui_view_stack[token][0]=m->ui_view_scale;m->ui_view_stack[token][1]=m->ui_view_anchor;
    function_ui_view(native,1.f/pixel_aspect,anchor);
    return token;
}

u32 dr_native_ui_view_begin_default(DrNativeCpu* native,float pixel_aspect,float anchor) {
    const GcnNativeMachine* m=native->host;
    if(m->ui_view_depth)return UINT32_MAX;
    return dr_native_ui_view_begin(native,pixel_aspect,anchor);
}

/* Texture-copy source columns for a 2D effect drawn in a widened space:
 * EFB x = ax * guest x + bx. Restore in reverse order, as UI views. */
static void function_copy_view(DrNativeCpu* native,float ax,float bx) {
#if defined(GCNLLR_NATIVE_RENDERER) && !defined(GCNLLR_SOFTWARE_GRAPHICS)
    GcnNativeMachine* m=native->host;
    if(m->copy_view_ax==ax && m->copy_view_bx==bx)return;
    if(!gcn_native_graphics_flush_gather(&m->graphics) || !gcnllr_native_gx_copy_view(ax,bx)) {
        m->failed=true;function_leave(m);
    }
    m->copy_view_ax=ax;m->copy_view_bx=bx;
#else
    (void)native;(void)ax;(void)bx;
#endif
}

u32 dr_native_copy_view_begin(DrNativeCpu* native,float ax,float bx) {
    GcnNativeMachine* m=native->host;
    if(!m->copy_view_depth){m->copy_view_ax=1.f;m->copy_view_bx=0.f;}
    if(ax==1.f && bx==0.f && !m->copy_view_depth)return UINT32_MAX;
    if(!isfinite(ax) || ax<=0.f || !isfinite(bx) || m->copy_view_depth>=8u)
        function_unsupported(native,native->instruction_pc,m->copy_view_depth);
    const u32 token=m->copy_view_depth++;
    m->copy_view_stack[token][0]=m->copy_view_ax;m->copy_view_stack[token][1]=m->copy_view_bx;
    function_copy_view(native,ax,bx);
    return token;
}

void dr_native_copy_view_end(DrNativeCpu* native,u32 token) {
    if(token==UINT32_MAX)return;
    GcnNativeMachine* m=native->host;
    if(token+1u!=m->copy_view_depth)function_unsupported(native,native->instruction_pc,token);
    --m->copy_view_depth;
    function_copy_view(native,m->copy_view_stack[token][0],m->copy_view_stack[token][1]);
}

void dr_native_ui_view_end(DrNativeCpu* native,u32 token) {
    if(token==UINT32_MAX)return;
    GcnNativeMachine* m=native->host;
    if(token+1u!=m->ui_view_depth)function_unsupported(native,native->instruction_pc,token);
    --m->ui_view_depth;
    function_ui_view(native,m->ui_view_stack[token][0],m->ui_view_stack[token][1]);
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

#ifdef GCNLLR_NETPLAY_VIEW_ENTRY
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
#ifdef GCNLLR_NETPLAY_VIEW_ENTRY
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
    } else
#endif
    if(m->session_tick_p) {
        /* Session playback of title-tick admissions without the queue. */
        session_title_tick(m);
        if(m->failed || m->quit)function_leave(m);
    }
#if defined(GCNLLR_RECOMP_NETPLAY) && !defined(GCNLLR_NETPLAY_FIELD_INPUT)
    if(gcn_netplay_active(&m->netplay)) {
        /* A title-side input boundary runs outside the nested VI/SI device
         * callbacks, so peer waits can service the window and debugger. */
        netplay_pads(m);
        if(m->failed || m->quit)function_leave(m);
    }
#endif
}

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
    GCN_DEV(++m->dev_function_services);
    ++m->function_services;++m->function_service_serial;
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

/* Skip whole iterations only for a proven, read-only MEM1 poll:
 * lwz rD,d(rA) / cmplwi or cmpwi rD,0 / beq -8. The branch already
 * took the loop edge. Revalidate the instructions and live word after
 * each service (including interrupts and mod writes). The generated body
 * performs the final load, comparison and deadline-crossing branch. */
static void function_poll_wait(DrNativeCpu* native,u32 pc) {
    GcnNativeMachine* m=native->host;
    if(native->resume || native->deadline<=native->work ||
       native->deadline-native->work<=3 || (pc&3))return;
    // A speculative poll must never materialize producer data or bypass
    // an observed byte, an alias override or a device callback.
    const u8* code=dr_native_mem1_read_span(native,pc,12);
    if(!code)return;
    const u32 load=dr_native_read_be(code,4),cmp=dr_native_read_be(code+4,4);
    const u32 rd=(load>>21)&31u,ra=(load>>16)&31u;
    if((load>>26)!=32 || !ra || ra==rd ||
       (cmp&~0x04000000u)!=(0x28000000u|(rd<<16)) ||
       dr_native_read_be(code+8,4)!=0x4182fff8u)return;
    const u32 base=ra<14 ? native->gpr[ra] : native->nonvolatile_gpr[ra-14];
    const u32 address=base+(u32)(int16_t)load;
    if(address&3u)return;
    const u8* word=dr_native_mem1_read_span(native,address,4);
    if(!word || dr_native_read_be(word,4)!=0)return;
    const u64 skip=(native->deadline-native->work-1)/3*3;
    native->work+=skip;
    m->function_idle.skipped+=skip;
}

/* Repeated register snapshots estimate idle time for diagnostics only.
 * They are never sufficient to authorize skipping a guest instruction. */
static void function_service_generated(DrNativeCpu* native,u32 pc) {
    GcnNativeMachine* m=native->host;
    ++m->function_generated_services;
    GcnIdleSpin* idle=&m->function_idle;
    u32 regs[36];
    memcpy(regs,native->gpr,18u*sizeof(u32));
    memcpy(regs+18,native->nonvolatile_gpr,18u*sizeof(u32));
    _Static_assert(offsetof(DrNativeCpu,xer)==offsetof(DrNativeCpu,gpr)+17u*sizeof(u32),"gpr/cr/lr/ctr/xer layout");
    if(idle->armed && idle->pc==pc && idle->exit_serial==m->function_service_serial &&
       idle->msr==m->cpu->msr && native->work>=idle->exit_work && !memcmp(idle->regs,regs,sizeof(regs))) {
        ++idle->spins;
        idle->cycles+=native->work-idle->exit_work;
        idle->ticks+=gcn_frame_now()-idle->exit_ticks;
    }
    idle->armed=false;
    function_service(native,pc);
    idle->armed=true;idle->pc=pc;idle->msr=m->cpu->msr;
    idle->exit_serial=m->function_service_serial;
    memcpy(idle->regs,native->gpr,18u*sizeof(u32));
    memcpy(idle->regs+18,native->nonvolatile_gpr,18u*sizeof(u32));
    function_poll_wait(native,pc);
    idle->exit_work=native->work;
    idle->exit_ticks=gcn_frame_now();
}

static void function_wait_timebase(DrNativeCpu* native,u32 pc,u32 target) {
    GcnNativeMachine* m=native->host;
    u32 now=(u32)m->cpu->timebase;
    if(!((now-target)&0x80000000u))return;
    ++m->function_waits;
    GCN_DEV(++m->dev_timebase_waits);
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
#define FRAME_WAIT(outcome,value) (++m->frame_wait[GCN_FRAME_WAIT_##outcome],(value))
#include "idle_pollers.inc"

#if defined(GCNLLR_LOAD_PHASE) && defined(GCNLLR_RESIDENT_FILES)
static bool function_resident_load(void* user) {
    GcnNativeMachine* m=user;
    if(!m->title_entered || !m->function_entries || m->function_code_dirty ||
       load_pc-GC_RAM_BASE>=m->cpu->ram_size || !m->function_entries[(load_pc-GC_RAM_BASE)/4] ||
       m->session_fast || gcn_recompcore_linked(m->firmware))return false;
#ifdef GCNLLR_RECOMP_NETPLAY
    if(gcn_netplay_active(&m->netplay))return false;
#endif
    const u8* seq=dr_native_mem1_read_span(&m->function_cpu,load_seq,8);
    if(!seq || dr_native_read_be(seq,4)!=load_value)return false;
    const u32 state=dr_native_read_be(seq+4,4);
    return state>=load_first && state<=load_last;
}
#endif
static bool frame_wait_safe(DrNativeCpu* native,u32 queue_addr,bool loop,bool sdk_yield,bool* group) {
    GcnNativeMachine* m=native->host;
    if(m->function_interrupt)return FRAME_WAIT(BAIL_INTERRUPT,false);
    if(!(m->cpu->msr&PPC_MSR_EE))
        return loop ? FRAME_WAIT(LOOP_EE_OFF,false) : FRAME_WAIT(BAIL_EE_OFF,false);
    const u8* context=dr_native_mem1_read_span(native,GC_RAM_BASE+0xd4u,4);
    const u8* thread=dr_native_mem1_read_span(native,GC_RAM_BASE+0xe4u,4);
    if(!context || !thread || !dr_native_read_be(thread,4) ||
       dr_native_read_be(context,4)!=dr_native_read_be(thread,4))
        return FRAME_WAIT(BAIL_NOT_THREAD,false);
    const u8* queue=dr_native_mem1_read_span(native,queue_addr,4);
    if(!queue)return FRAME_WAIT(BAIL_GUARD,false);
    const u32 ready=dr_native_read_be(queue,4);
    if(sdk_yield) {
        /* SelectThread appends the running OSThread to its priority FIFO,
         * then takes the head at the highest set bit. A strictly lower
         * priority cannot run on this yield. Equal priority can. */
        const u8* current=dr_native_mem1_read_span(native,dr_native_read_be(thread,4),0x2d4u);
        if(!current || dr_native_read_be(current+0x2c8,2)!=2 ||
           dr_native_read_be(current+0x2cc,4)!=0)return FRAME_WAIT(BAIL_NOT_THREAD,false);
        const u32 priority=dr_native_read_be(current+0x2d0,4);
        if(priority>=32)return FRAME_WAIT(BAIL_GUARD,false);
        const u32 eligible=ready>>(31u-priority);
        if(!eligible)return true;
        if(eligible>1)return FRAME_WAIT(HIGHER,false);
#ifdef GCNLLR_IDLE_DATA
        if(group) {
            *group=true;
            return idle_peers(native,dr_native_read_be(thread,4),priority);
        }
#else
        (void)group;
#endif
    }
    if(ready)
        return loop ? FRAME_WAIT(LOOP_READY_QUEUE,false) : FRAME_WAIT(BAIL_READY_QUEUE,false);
    return true;
}

/* The caller's code guard is checked by function_service. The skipped SDK
 * call and its callees must remain native, too, including after a mod write. */
static bool frame_wait_entries(GcnNativeMachine* m,const u32* sdk) {
    if(sdk)for(unsigned i=0;i<4;i++) {
        const u32 offset=sdk[i]-GC_RAM_BASE;
        if((offset&3u) || offset>=m->cpu->ram_size || !m->function_entries[offset/4u])return false;
    }
    return true;
}

static bool frame_wait_impl(DrNativeCpu* native,u32 pc,u32 ready_queue,u32 pending_slots,
                            u32 aborted,u64 started,const u32* sdk) {
    GcnNativeMachine* m=native->host;
    if(!frame_wait_safe(native,ready_queue,false,false,NULL))return false;
    if(!frame_wait_entries(m,sdk) || !dr_native_mem1_read_span(native,pending_slots,4))
        return FRAME_WAIT(BAIL_GUARD,false);
    u64 abort_ticks=0;
    if(aborted) {
        const u8* bus_clock=dr_native_mem1_read_span(native,GC_RAM_BASE+0xf8u,4);
        if(!bus_clock || !dr_native_mem1_read_span(native,aborted,1))return FRAME_WAIT(BAIL_GUARD,false);
        abort_ticks=(u64)(dr_native_read_be(bus_clock,4)/4000u)*250u;
        if(!abort_ticks)return FRAME_WAIT(BAIL_GUARD,false);
    }
    ++m->function_waits;
    ++m->frame_wait_count;
    GCN_DEV(++m->dev_frame_slot_waits);
    for(;;) {
        function_service(native,pc);
        if(native->resume)return FRAME_WAIT(DONE_RESUME,true);
        if(!frame_wait_safe(native,ready_queue,true,false,NULL))return false;
        const u8* pending=dr_native_mem1_read_span(native,pending_slots,4);
        const u8* stop=aborted ? dr_native_mem1_read_span(native,aborted,1) : NULL;
        if(!pending || (aborted && !stop) || !frame_wait_entries(m,sdk))
            return FRAME_WAIT(BAIL_GUARD,false);
        if((s32)dr_native_read_be(pending,4)<=0 || (stop && *stop))return FRAME_WAIT(DONE_SLOTS,true);
        u64 advance=machine_device_deadline(m);
        if(!advance)advance=1;
        if(aborted) {
            const u64 elapsed=m->cpu->timebase-started;
            if(elapsed>=abort_ticks)return FRAME_WAIT(DONE_DEADLINE,true);
            const u64 until_abort=(abort_ticks-elapsed)*12u-m->clock_registers.remainder;
            if(advance>until_abort)advance=until_abort;
        }
        m->frame_wait_cycles+=advance;
        function_advance_time(m,advance);
    }
}

bool dr_native_wait_frame_slot(DrNativeCpu* native,u32 pc,u32 ready_queue,
                              u32 pending_slots,u32 aborted,u64 started) {
    return frame_wait_impl(native,pc,ready_queue,pending_slots,aborted,started,NULL);
}

bool dr_native_yield_wait(DrNativeCpu* native,u32 pc,u32 ready_queue,u32 pending_slots,const u32* sdk) {
    return frame_wait_impl(native,pc,ready_queue,pending_slots,0,0,sdk);
}

/* At an SDK yield entry in a declared idle loop, advance only to the
 * first real device event. The original yield and the caller's checks
 * still run, including any GPU recovery or application timeout. */
#ifdef GCNLLR_IDLE_DATA
static void idle_yield_event(DrNativeCpu* native,u32 pc,u32 ready_queue) {
    GcnNativeMachine* m=native->host;
    bool group=false;
    if(!frame_wait_safe(native,ready_queue,false,true,&group))return;
    function_clock_commit(m,NATIVE_TIME_SERVICE);
    if(m->clock_registers.decrementer_pending || dol_interrupts_external_pending(&m->interrupts)) {
        ++m->frame_wait[GCN_FRAME_WAIT_PENDING];
        return;
    }
    const u64 delta=machine_device_deadline(m);
    if(!delta || delta==UINT64_MAX){++m->frame_wait[GCN_FRAME_WAIT_BAIL_GUARD];return;}
    ++m->frame_wait[group ? GCN_FRAME_WAIT_GROUP : GCN_FRAME_WAIT_SOLO];
    ++m->function_waits;
    ++m->frame_wait_count;
    GCN_DEV(++m->dev_frame_slot_waits);
    m->frame_wait_cycles+=delta;
    function_advance_time(m,delta);
    function_service(native,pc);
}

void dr_native_idle_poll(DrNativeCpu* native) {
    GcnNativeMachine* m=native->host;
    for(unsigned i=0;i<IDLE_COUNT;i++) {
        const IdlePoller* p=&idle_pollers[i];
        if(native->lr!=p->return_pc)continue;
        const u8* thread=dr_native_mem1_read_span(native,GC_RAM_BASE+0xe4u,4);
        if(!thread || (p->thread && dr_native_read_be(thread,4)!=p->thread)) {
            ++m->frame_wait[GCN_FRAME_WAIT_BAIL_NOT_THREAD];return;
        }
        if(m->function_code_dirty){++m->frame_wait[GCN_FRAME_WAIT_PIN];return;}
        for(unsigned j=0;j<sizeof(idle_sdk_entries)/sizeof(idle_sdk_entries[0]);j++) {
            const u32 at=idle_sdk_entries[j]-GC_RAM_BASE;
            if(at>=m->cpu->ram_size || !m->function_entries[at/4u]) {
                ++m->frame_wait[GCN_FRAME_WAIT_PIN];return;
            }
        }
        if(!idle_conditions(native,i))return;
        idle_yield_event(native,idle_sdk_entries[0],idle_bits);
        return;
    }
}
#endif
#undef FRAME_WAIT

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

/* A host memory access that cannot complete: the graphics owner could not
 * prepare a MEM1 page, or a gather-pipe write failed. Both already set
 * m->failed, so the session ends here in every build; no guest instruction
 * is retried on the interpreter. */
static _Noreturn void function_memory_fault(DrNativeCpu* native,u32 address) {
    GcnNativeMachine* m=native->host;
    fprintf(stderr,"[system-function-native] host memory preparation failed address=%08X near pc=%08X "
                   "(graphics MEM1 page or gather-pipe write); the session stops\n",
            address,native->instruction_pc);
    m->failed=true;
    function_leave(m);
}

#if GCNLLR_GPU_RESOURCE_EPOCHS
/* The scalar memory unit asks only for flagged pages. Keep the optional
 * observer on the host side of the existing generated CPU ABI. */
bool dr_native_write_overlaps(const DrNativeCpu* native,u32 page,u32 offset,u32 limit) {
    const GcnNativeMachine* m=native->host;
    return gcn_resident_page_overlaps(m->graphics.resource_bounds[page],offset,limit);
}
#endif
// A binding must explicitly opt into delayed, keyed results. Callers with
// immediate data dependencies continue through their ordinary MMIO reads.
int dr_native_depth_points(DrNativeCpu* native,u32* records,u32 count,u32 capacity) {
#if defined(GCNLLR_NATIVE_RENDERER) && !defined(GCNLLR_SOFTWARE_GRAPHICS)
    extern int gcnllr_native_gx_depth_points(u32*,u32,u32,u32*,u32*);
    GcnNativeMachine* m=native->host;
    GcnNativeGraphics* g=&m->graphics;
    if(!g->renderer || count>capacity)return -1;
    u32 completed=0,pending=0;
    if((count && !gcn_native_graphics_submit_points(g)) ||
       !gcnllr_native_gx_depth_points(records,count,capacity,&completed,&pending))
        function_memory_fault(native,0xc8400000u);
    g->efb_peeks+=count;g->deferred_batches+=count!=0;g->deferred_points+=count;
    g->deferred_results+=completed;g->deferred_late+=pending!=0;
    return (int)completed;
#else
    (void)native;(void)records;(void)count;(void)capacity;return -1;
#endif
}
static inline void scalar_callback(GcnNativeMachine* m,u32 address,unsigned size,bool writing) {
    if((address&~0x40000000u)-0x80000000u>=m->cpu->ram_size) {
        ++m->scalar_device;++m->scalar_class[address>>28];
    }
    else if(writing && m->cpu->reserve_valid)++m->scalar_reservation;
    else if(writing && g_mem_write_journal)++m->scalar_journal;
    else if((address&4095u)>4096u-size)++m->scalar_cross;
    else ++m->scalar_flagged;
}

static u32 function_read(DrNativeCpu* native, u32 address, unsigned size) {
    GcnNativeMachine* m=native->host;
    const bool device=canonical_io(address)-0xC8000000u<0x08000000u;
    scalar_callback(m,address,size,false);
    if(device)function_clock_commit(m,NATIVE_TIME_READ);
    if(!function_memory_ready(m,address,size,false))
        function_memory_fault(native,address);
    u32 result;
    switch(size) {
    case 1: result=mem_read8(m->cpu,address);break;
    case 2: result=mem_read16(m->cpu,address);break;
    case 4: result=mem_read32(m->cpu,address);break;
    default:function_memory_fault(native,address);
    }
    if(device)function_limit_deadline(m,native);
    return result;
}

/* Called only for pipe reservation, burst completion or a device
 * observation. The middle of a private burst has no clock boundary. */
static void function_gather(DrNativeCpu* native,u32 address,unsigned size,u32 value) {
    GcnNativeMachine* m=native->host;
    GcnNativeGraphics* gpu=&m->graphics;
    ++m->gather_stores;m->gather_bytes+=size;
    const bool complete=gpu->gather_size+size>=32u;
    const bool pending=gcn_native_graphics_service_needed(gpu);
    if(complete && (!pending || gpu->batch_size==sizeof(gpu->batch) ||
       gpu->direct_fifo.ready_size==sizeof(gpu->batch)))
        function_clock_commit(m,NATIVE_TIME_GATHER);
#if GCNLLR_GX_ONE_COPY
    if(gpu->direct_gather && gpu->gather_size+size==32u && (size==4 || size==2 || size==1) &&
       !mmio_profile_enabled && !gpu->failed && !m->failed && !(size==4 && value==0x45000002u)) {
        if(!gcn_native_graphics_finish_word(gpu,size,value))m->failed=true;
        services_changed(m,canonical_io(address));
    } else
#endif
        write_io(m->cpu,canonical_io(address),value,(u8)size);
#if GCNLLR_GX_ONE_COPY
    native->gather.reserve_first=!gpu->direct_gather || gpu->gather_size!=0;
#endif
    if(m->failed)function_memory_fault(native,address);
    /* The CP high-water interrupt can become pending during an already
     * scheduled batch. With the reader stopped at a breakpoint, waiting
     * for the next device tick can let the producer lap the read pointer.
     * Yield at the next native boundary, after the store has completed. */
    if(complete && gpu->cp.irq_level && (m->cpu->msr&PPC_MSR_EE) &&
       dol_interrupts_external_pending(&m->interrupts))
        native->deadline=native->work;
    else if(!pending && gcn_native_graphics_service_needed(gpu))
        function_limit_deadline(m,native);
}

static void function_write(DrNativeCpu* native, u32 address, unsigned size, u32 value) {
    GcnNativeMachine* m=native->host;
    const u32 io=canonical_io(address);
    if(io-0xCC008000u<0x20u) {
        function_gather(native,address,size,value);
        return;
    }
    scalar_callback(m,address,size,true);
    if(io-0xC8000000u<0x08000000u)function_clock_commit(m,NATIVE_TIME_WRITE);
    if(!function_memory_ready(m,address,size,true))
        function_memory_fault(native,address);
    switch(size) {
    case 1:mem_write8(m->cpu,address,(u8)value);break;
    case 2:mem_write16(m->cpu,address,(u16)value);break;
    case 4:mem_write32(m->cpu,address,value);break;
    default:function_memory_fault(native,address);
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
        if(offset-FUNCTION_EXTERNAL_VECTOR<FUNCTION_OS_VECTOR_SIZE ||
           offset-FUNCTION_DECREMENTER_VECTOR<FUNCTION_OS_VECTOR_SIZE ||
           offset-FUNCTION_FP_VECTOR<FUNCTION_OS_VECTOR_SIZE)
            m->function_vectors&=(u8)~FUNCTION_CHECKED_FP;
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
        GCN_DEV(dev_exception(m,GCN_EXCEPTION_SYSTEM_CALL,m->cpu->pc,native->gpr[1],native->gpr[3],native->lr));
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
        if(m->cpu->exception)function_exception_fallback(native,pc);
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
            function_restart(native,pc,m->cpu->pc);
        break;
    case DR_NATIVE_WAIT_TB_LOW:function_wait_timebase(native,pc,value);break;
    }
    if(m->cpu->exception)function_exception_fallback(native,pc);
    if(m->failed)function_unsupported(native,pc,selector);
    if(decrementer_write)function_limit_deadline(m,native);
    if((m->cpu->msr&PPC_MSR_EE) && (m->clock_registers.decrementer_pending ||
           dol_interrupts_external_pending(&m->interrupts)))
        native->deadline=native->work;
    return result;
}

static void function_enter_page(GcnNativeMachine* m,u32 address) {
    const u32 page=((address&~0x40000000u)-GC_RAM_BASE)>>12;
    if(page<m->function_cpu.enter_page_count)m->function_enter_pages[page>>5]|=1u<<(page&31u);
}

/* A bound REL section whose live code no longer verifies loses its entries
 * and continuation points; its bias stays, so the module still unlinks and
 * a later write that restores the code republishes it. */
static void function_withdraw_rel(GcnNativeMachine* m) {
    for(size_t i=0;m->function_rels && i<dr_native_rel_code_count;++i) {
        const DrNativeRelCode* code=dr_native_rel_codes[i];
        if(!code->bias || !*code->bias || m->function_rel_withdrawn[i] ||
           gcn_native_rel_current(m->function_rels,(u32)i))continue;
        const u32 bias=*code->bias;
        for(size_t j=0;j<code->entry_count;++j) {
            const DrNativeEntry* entry=code->entries+j;
            m->function_entries[(entry->address+bias-GC_RAM_BASE)/4u]=NULL;
            function_points_mark(m,entry->continuations,bias,false);
        }
        m->function_rel_withdrawn[i]=1;
        ++m->function_withdrawn_rel;
        ++m->function_withdrawals;
        fprintf(stderr,"[system-function-native-rel] withdrawn id=%u section=%u live=%08X entries=%zu\n",
                code->module_id,code->section,code->canonical+bias,code->entry_count);
    }
}

/* Rebuild only at code-publication boundaries. A changed function loses its
 * entry while unaffected functions remain available, including after fallback. */
static void function_refresh_entries(GcnNativeMachine* m) {
    if(!m->function_entries || !m->function_code_dirty)return;
    m->function_code_dirty=false;
    memset(m->function_enter_pages,0,(m->function_cpu.enter_page_count+31u)/32u*sizeof(u32));
    size_t invalid=0;
    for(size_t i=0;i<dr_native_dol_count;++i) {
        const DrNativeEntry* entry=dr_native_dol_entries+i;
        const u32 offset=entry->address-GC_RAM_BASE;
        const bool valid=function_code_matches(m,offset,entry->size,entry->digest);
        m->function_entries[offset/4u]=valid ? entry->run : NULL;
        if(!valid)function_enter_page(m,entry->address);
        invalid+=!valid;
    }
    m->function_invalid_entries=invalid;
    if(m->function_rels) {
        (void)gcn_native_rel_refresh(m->function_rels,function_publish_rel,m);
        function_withdraw_rel(m);
        for(size_t i=0;i<dr_native_rel_code_count;++i) {
            const DrNativeRelCode* code=dr_native_rel_codes[i];
            if(!m->function_rel_withdrawn[i])continue;
            for(size_t j=0;j<code->entry_count;++j)function_enter_page(m,code->entries[j].address+*code->bias);
        }
    }
    function_update_enter(m);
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
    GCN_DEV((++m->dev_enters,m->dev_entries[m->dev_entry_cursor++%GCN_DEV_ENTRY_HISTORY]=pc));
    const bool changed=m->function_code_dirty;
    function_refresh_entries(m);
    if(changed)function_fallback(native,pc,pc,DR_NATIVE_MISS_CODE);
    const u32 offset=(pc&~0x40000000u)-GC_RAM_BASE;
    if((offset&3u) || offset>=m->cpu->ram_size || !m->function_entries[offset/4u])
        function_fallback(native,pc,pc,DR_NATIVE_MISS_CODE);
}

/* Bodies with per-instruction state check every entry, and development
 * builds do so to record every entry in their ring. Otherwise a changed-code
 * notice makes the next entry refresh the catalog; after that only entries on
 * pages of code that differs from its catalog body (invalid DOL entries,
 * withdrawn REL sections) are checked, and none once all code matches. */
static void function_update_enter(GcnNativeMachine* m) {
#if GCNLLR_NATIVE_INSTRUCTION_STATE || GCNLLR_DEVELOPMENT
    m->function_cpu.enter=function_enter;
    m->function_cpu.enter_pages=NULL;
#else
    const bool differs=m->function_invalid_entries || m->function_withdrawn_rel;
    m->function_cpu.enter=m->function_code_dirty || differs ? function_enter : NULL;
    m->function_cpu.enter_pages=!m->function_code_dirty && differs ? m->function_enter_pages : NULL;
#endif
}

/* The interpreter hands back at a verified entry or call-return point. */
static bool function_can_enter(GcnNativeMachine* m) {
    if(!m->function_entries)return m->cpu->pc==dr_native_dol_entry || m->title_entered;
    function_refresh_entries(m);
    return function_native_at(m,m->cpu->pc,NULL)!=NULL;
}

#ifdef GCNLLR_GAME_STATE
/* A fresh process has no dispatch entries for OSLink calls that ran before
 * the snapshot. The restored SDK list supplies candidate headers only. Use
 * the normal live section and instruction checks before publishing each
 * module. Unrecognized or changed code retains counted fallback. */
static void function_restore_rels(GcnNativeMachine* m) {
    const u8* head=function_ram(m,0x30C8u,4);
    u32 header=head ? dr_native_read_be(head,4) : 0;
    u32 previous=0;
    for(u32 visited=0;header && visited<1024u;++visited) {
        if((header&3u) || header<GC_RAM_BASE)break;
        const u8* module=function_ram(m,header-GC_RAM_BASE,12);
        if(!module || dr_native_read_be(module+8,4)!=previous)break;
        const u32 next=dr_native_read_be(module+4,4);
        if(!gcn_native_rel_linked(m->function_rels,header,function_publish_rel,m))
            fprintf(stderr,"[system-function-native-rel] snapshot binding rejected header=%08X\n",header);
        previous=header;
        header=next;
    }
}
#endif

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
    u32* points=calloc((m->cpu->ram_size+127u)/128u,sizeof(*points));
    const u32 enter_page_count=(m->cpu->ram_size+4095u)/4096u;
    u32* enter_pages=calloc((enter_page_count+31u)/32u,sizeof(*enter_pages));
    u8* withdrawn=calloc(dr_native_rel_code_count ? dr_native_rel_code_count : 1u,1u);
    if(!points || !enter_pages || !withdrawn) {
        gcn_native_rel_destroy(m->function_rels);
        m->function_rels=NULL;
        free(sections);free(linked);free(points);free(enter_pages);free(withdrawn);
        return false;
    }
    m->function_points=points;
    m->function_enter_pages=enter_pages;
    m->function_rel_withdrawn=withdrawn;
    for(size_t i=0;i<dr_native_dol_count;++i)
        function_points_mark(m,dr_native_dol_entries[i].continuations,0,true);
    m->function_rel_sections=sections;
    m->function_entries=linked;
    /* Producer-owned ranges stay live until the CPU exits. A sample outside
     * the ranges can use backing RAM without dispatching through GX. */
    m->function_cpu=(DrNativeCpu){.linked=linked,.service=function_service_generated,
        .mem1=m->cpu->ram,
        .mem1_size=g_ppc_guest_aliases_overlap_mem1 ? 0u : m->cpu->ram_size,
        .memory_pages=gcnllr_memory_pages,
        // locked_cache_dma completes on this thread before the next
        // instruction. Journals and reservations still gate direct stores.
        .locked_cache=m->locked_cache,
        .locked_cache_size=g_ppc_guest_aliases_overlap_mem1 ? 0u : sizeof(m->locked_cache),
        .quant_device=&m->scalar_quant_device,
        .mem1_page_ranges=m->graphics.resident_bounds,
        .mem1_page_range_flag=m->graphics.resident_bounds ? GCN_RESIDENT_PAGE_FLAG : 0u,
#if GCNLLR_GX_ONE_COPY
        .mem1_shared_range=&m->graphics.direct_fifo.memory_range,
        .mem1_shared_range_flag=GCN_GX_FIFO_PAGE_FLAG,
#endif
        .direct_stores=!g_mem_write_journal && !m->cpu->reserve_valid,
        .gather={.data=m->graphics.gather,.size=&m->graphics.gather_size,
            .bytes=&m->graphics.bytes,.failed=&m->failed,.device_failed=&m->graphics.failed,
            .redirected=&m->graphics.direct_gather,.storage=&m->graphics.direct_fifo.storage,
            .cursor=&m->graphics.direct_fifo.cursor,.reserve_first=GCNLLR_GX_ONE_COPY!=0,
#if GCNLLR_INDEPENDENT_SERVICES
            .dirty_domains=&m->domains.dirty,.domain_bit=GCN_DOMAIN_GPU,
#endif
            .observe=m->graphics.renderer && !mmio_profile_enabled ? function_gather : NULL},
        .read=function_read,.write=function_write,.system=function_system,
        .thread_save=function_thread_save,.rel_transition=function_rel_transition,.gqr=m->cpu->gqr,
        .unsupported=function_unsupported,.host=m,.fallback=function_fallback,.enter=function_enter,
        .fp_unavailable=function_fp_unavailable,.msr=&m->cpu->msr,
        .enter_base=GC_RAM_BASE,.enter_page_count=enter_page_count};
#ifdef GCNLLR_NATIVE_DEBUG
    if(m->function_replay)m->function_cpu.observe_entry=function_observe_entry;
#endif
#ifdef GCNLLR_NETPLAY_OVERLAY_ENTRY
    if(m->pixel_aspect_address)m->function_cpu.observe_entry=function_observe_entry;
#endif
#if defined(GCNLLR_RECOMP_NETPLAY) && !defined(GCNLLR_NETPLAY_FIELD_INPUT)
    if(gcn_netplay_active(&m->netplay))m->function_cpu.observe_entry=function_observe_entry;
#endif
    if(m->session_tick_p)m->function_cpu.observe_entry=function_observe_entry;
#ifdef GCNLLR_GAME_STATE
    if(m->restore_function_rels && m->function_rels)function_restore_rels(m);
#endif
    m->function_code_dirty=true;
    }
    m->function_cpu.work=m->function_work;
    m->function_cpu.deadline=m->function_work;
    m->function_cpu.resume=NULL;m->function_cpu.frame=NULL;
    m->function_cpu.continue_pc=0;m->function_cpu.unretired=0;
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
    if(!function_native_at(m,m->cpu->pc,NULL)) {
        ++m->native_misses;m->function_fallback_requested=true;
        begin_title_presentation(m);
        return true;
    }
    m->function_running=true;
    GCN_DEV(m->dev_miss_active=false);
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
        /* A restart of the root fiber re-enters here with the guest state
         * already published in the native bank and m->cpu->pc. */
        (void)setjmp(m->function_restart);
        const u32 end=function_run_native(m,m->cpu->pc);
        function_clock_commit(m,NATIVE_TIME_SHUTDOWN);
        function_publish_state(&m->function_cpu,end);
    }
    gcn_frame_phase(&m->frame_cost,previous);
    m->function_running=false;
    function_threads_close(m);
    m->function_interrupt=NULL;
    m->function_cpu.frame=NULL;
    return !m->failed;
}

static void function_cpu_close(GcnNativeMachine* m) {
    idle_report(m);
    const GcnNativeRelStats rel=gcn_native_rel_stats(m->function_rels);
    fprintf(stderr,"[system-function-idle] services=%llu generated=%llu idle-spins=%llu idle-cycles=%llu work-cycles=%llu skipped-cycles=%llu idle-ms=%.3f\n",
            (unsigned long long)m->function_services,(unsigned long long)m->function_generated_services,
            (unsigned long long)m->function_idle.spins,(unsigned long long)m->function_idle.cycles,
            (unsigned long long)m->function_cpu.work,(unsigned long long)m->function_idle.skipped,gcn_frame_ns(&m->frame_cost,m->function_idle.ticks)/1e6);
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
    free(m->function_points);
    free(m->function_enter_pages);
    free(m->function_rel_withdrawn);
    m->function_rel_sections=NULL;
    m->function_entries=NULL;
    m->function_points=NULL;
    m->function_enter_pages=NULL;
    m->function_rel_withdrawn=NULL;
    fprintf(stderr,"[system-function-native] continuations=%llu restarts=%llu fp-deliveries=%llu instruction-state=%u "
                   "invalid-dol-entries=%zu rel-withdrawals=%llu rel-withdrawn=%zu\n",
            (unsigned long long)m->function_continuations,(unsigned long long)m->function_restarts,
            (unsigned long long)m->function_fp_deliveries,(unsigned)GCNLLR_NATIVE_INSTRUCTION_STATE,
            m->function_invalid_entries,(unsigned long long)m->function_withdrawals,m->function_withdrawn_rel);
}
