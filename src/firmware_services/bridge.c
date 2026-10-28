/* SPDX-License-Identifier: MIT */
#include "gcnllr/firmware_services.h"
#include "gcnllr/memory_access.h"
#include "gxruntime/guest_memory_dirty.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

/* The maintained providers compile through compat.h against the actual CPU
 * ABI. Only their old cycle accumulator is replaced, never guest registers. */
u64 gcn_ipl_spent;
static GcnFirmwareServices services;
static u64 calls;
static bool failed;
static bool profiling;
static struct {u32 address;u64 attempted,budget_declined,input_declined,completed;} profile[32];
static unsigned profile_count;
#ifndef GCNLLR_FIRMWARE_ATOMIC_LIMIT
#define GCNLLR_FIRMWARE_ATOMIC_LIMIT 0
#endif
#ifndef GCNLLR_FIRMWARE_PLANNED_LAYOUT
#define GCNLLR_FIRMWARE_PLANNED_LAYOUT 0
#endif
#if GCNLLR_FIRMWARE_PLANNED_LAYOUT
void gcn_ipl_font_plan_begin(CPUState*);
void gcn_ipl_font_plan_end(CPUState*);
#endif
static u64 late_finishes,late_cycles;
static u32 latest_finish;
static void operation_report(void) {
    if(GCNLLR_FIRMWARE_ATOMIC_LIMIT)fprintf(stderr,
        "[firmware-operation-timing] provider=bounded limit=%u late_finishes=%llu late_cycles=%llu max_lateness=%u\n",
        (unsigned)GCNLLR_FIRMWARE_ATOMIC_LIMIT,(unsigned long long)late_finishes,
        (unsigned long long)late_cycles,latest_finish);
}
#ifndef GCNLLR_FIRMWARE_SPANS
#define GCNLLR_FIRMWARE_SPANS 0
#endif
static CPUState* write_scope;
static struct {u32 first,last;} write_ranges[32];
static unsigned write_range_count;
static void profile_report(void) {
    if(!profiling)return;
    for(unsigned i=0;i<profile_count;i++)fprintf(stderr,
        "[firmware-service-admission] pc=%08X attempted=%llu budget_declined=%llu input_declined=%llu completed=%llu\n",
        profile[i].address,(unsigned long long)profile[i].attempted,(unsigned long long)profile[i].budget_declined,
        (unsigned long long)profile[i].input_declined,(unsigned long long)profile[i].completed);
}
int gcn_ipl_math(CPUState*);
int gcn_ipl_gx(CPUState*);
int gcn_ipl_font(CPUState*);
u32 gcn_ipl_font_layout_cost(CPUState*);
u32 gcn_ipl_gx_su_cost(CPUState*,u32);
u32 gcn_ipl_gx_begin_cost(CPUState*);

void gcn_firmware_services_bind(const GcnFirmwareServices* value) {
    services=value?*value:(GcnFirmwareServices){0};calls=0;failed=false;
    late_finishes=late_cycles=0;latest_finish=0;
    if(GCNLLR_FIRMWARE_ATOMIC_LIMIT)atexit(operation_report);
    write_scope=NULL;write_range_count=0;
    profiling=getenv("GCNLLR_FIRMWARE_PROFILE")!=NULL;
    profile_count=0;memset(profile,0,sizeof(profile));
    if(profiling)atexit(profile_report);
}
u64 gcn_firmware_services_calls(void) {return calls;}
bool gcn_firmware_services_failed(void) {return failed;}
bool gcn_firmware_services_ready(void) {return !failed && services.writing && services.fifo;}
static bool fail(CPUState* cpu) {
    failed=true;if(cpu)cpu->exception|=PPC_EXC_PROGRAM;return false;
}
bool gcn_ipl_flush_writes(CPUState* cpu) {
    /* Publish earlier real stores even after a later operation has failed.
     * A failed commit is terminal and is never retried or replayed. */
    const unsigned count=write_range_count;write_range_count=0;
    for(unsigned i=0;i<count;i++)
        if(!services.commit || !services.commit(services.user,cpu,write_ranges[i].first,
                write_ranges[i].last-write_ranges[i].first))return fail(cpu);
    return !failed;
}
#if GCNLLR_FIRMWARE_SPANS
static bool native_writing(CPUState* cpu,u32 address,u32 size) {
    if(!services.prepare(services.user,cpu,address,size)) {
        /* Earlier stores are real even if a later preparation fails. */
        (void)gcn_ipl_flush_writes(cpu);return fail(cpu);
    }
    u32 first=address&0x1fffffffu,last=first+size;
    if(!size)return true;
    /* Only overlapping/adjacent writes merge; no unwritten holes publish. */
    for(unsigned i=0;i<write_range_count;) {
        if(first<=write_ranges[i].last && write_ranges[i].first<=last) {
            if(write_ranges[i].first<first)first=write_ranges[i].first;
            if(write_ranges[i].last>last)last=write_ranges[i].last;
            write_ranges[i]=write_ranges[--write_range_count];i=0;
        } else ++i;
    }
    if(write_range_count==32 && !gcn_ipl_flush_writes(cpu))return false;
    write_ranges[write_range_count].first=first;write_ranges[write_range_count++].last=last;
    return true;
}
#endif
bool gcn_ipl_replay_fifo(CPUState* cpu,const u8* bytes,u32 size) {
    if(!gcn_ipl_flush_writes(cpu))return false;
    if(!services.fifo || !services.fifo(services.user,cpu,bytes,size))return fail(cpu);
    return !failed;
}
bool gcn_ipl_writing(CPUState* cpu,u32 address,u32 size) {
    if(failed)return false;
    const u32 offset=address&0x1fffffffu;
    if(!cpu || !cpu->ram || offset>cpu->ram_size || size>cpu->ram_size-offset)return fail(cpu);
#if GCNLLR_FIRMWARE_SPANS
    if(write_scope==cpu && services.prepare && services.commit)return native_writing(cpu,address,size);
#endif
    if(!gcn_native_memory_prepare_pointer(cpu->ram,cpu->ram_size,
            cpu->ram+offset,size,true))return fail(cpu);
    if(!services.writing || !services.writing(services.user,cpu,address,size))return fail(cpu);
    return true;
}
int gcn_fifo_try_submit(CPUState* cpu,const u8* bytes,u32 size) {
    /* Suppress ordinary-write fallback after a terminal service error. */
    if(failed)return 1;
    if(!gcn_ipl_flush_writes(cpu))return 1;
    return services.fifo && services.fifo(services.user,cpu,bytes,size);
}
static u32 bound(CPUState* cpu,u32 address) {
    switch(address) {
    case 0x81339F14u:return 13;
    case 0x81339F48u:return 51;
    case 0x813074CCu:return 130;
    case 0x81307628u:return 130; /* Rotation reuses the transform, refunding 8. */
    case 0x8130786Cu:return 51;
    case 0x81307938u:return 133;
    case 0x8132D870u:return 108;
    case 0x81307B14u:return 259;
    case 0x8134D934u:return 65;
    case 0x8134C924u:return 139;
    case 0x8134CCF8u:return gcn_ipl_gx_su_cost(cpu,cpu->gpr[1]);
    case 0x8134B1B8u:return gcn_ipl_gx_begin_cost(cpu);
    case 0x81309474u:return 393;
    case 0x813095A8u:return 48;
    case 0x813096F4u:return 45;
    case 0x8130B3E4u:return 2;
    case 0x81308B6Cu:return gcn_ipl_font_layout_cost(cpu);
    default:return 0;
    }
}
bool gcn_firmware_services_call(CPUState* cpu,u32 address) {
    if(failed){if(cpu)cpu->exception|=PPC_EXC_PROGRAM;return true;}
#if GCNLLR_FIRMWARE_INLINE_GX
    /* Whole-function register-local providers run inside the native CPU turn.
     * Their bounded executor owns admission and earned cycles; an admitted
     * return stays in the AOT dispatcher rather than handing back the owner. */
    if(cpu && gcn_firmware_native_gx_entry(address)) {
        if(write_scope)return fail(cpu),true;
        write_scope=cpu;write_range_count=0;
        const bool handled=gcn_firmware_native_gx_call(cpu,address);
        const bool published=gcn_ipl_flush_writes(cpu);write_scope=NULL;
        return handled || !published;
    }
#endif
    if(!cpu || cpu->pc!=address || cpu->exception || !services.writing ||
       !services.fifo || g_ppc_guest_aliases_overlap_mem1)return false;
#if GCNLLR_FIRMWARE_PLANNED_LAYOUT
    const bool layout_scope=address==0x81308B6Cu;
    if(layout_scope)gcn_ipl_font_plan_begin(cpu);
#endif
    const u32 maximum=bound(cpu,address);
    unsigned index=32;
    if(profiling) {
        for(index=0;index<profile_count;index++)if(profile[index].address==address)break;
        if(index==profile_count && profile_count<32)profile[profile_count++].address=address;
        if(index<32)++profile[index].attempted;
    }
    s64 room=cpu->cycle_budget+cpu->downcount;
    if(cpu->cycle_deadline_budget>0 && cpu->cycle_deadline_budget+cpu->downcount<room)
        room=cpu->cycle_deadline_budget+cpu->downcount;
    /* The strict provider retains exact event-window admission. The bounded
     * HLE provider owns the whole native operation and defers an interior
     * event until its return. It must start in earned live time; it never
     * changes clocks, refunds executed work or reduces the charged cost.
     * The CPU owner retires the full actual downcount and services events.
     * Larger calls retain strict admission / original AOT execution. */
    const bool bounded=GCNLLR_FIRMWARE_ATOMIC_LIMIT &&
        maximum<=GCNLLR_FIRMWARE_ATOMIC_LIMIT && room>0;
    if(!maximum || cpu->cycle_budget<=0 || (room<(s64)maximum && !bounded)) {
#if GCNLLR_FIRMWARE_PLANNED_LAYOUT
        if(layout_scope)gcn_ipl_font_plan_end(cpu);
#endif
        if(index<32)++profile[index].budget_declined;
        return false;
    }
    const u32 saved_suffix=cpu->cycle_observation_suffix;
    if(write_scope)return fail(cpu),true;
    write_scope=cpu;write_range_count=0;
    cpu->cycle_observation_suffix=0;
    gcn_ipl_spent=0;
    const bool done=gcn_ipl_math(cpu) || gcn_ipl_gx(cpu) || gcn_ipl_font(cpu);
#if GCNLLR_FIRMWARE_PLANNED_LAYOUT
    if(layout_scope)gcn_ipl_font_plan_end(cpu);
#endif
    const bool published=gcn_ipl_flush_writes(cpu);write_scope=NULL;
    if(!published)return true;
    if(failed)return true;
    if(!done){if(index<32)++profile[index].input_declined;cpu->cycle_observation_suffix=saved_suffix;return false;}
    /* Callers have already earned any earlier block cycles. This atomic
     * service is bounded before its first write, and only charges its actual
     * maintained provider cost. The generated precise path handles short
     * windows and every unsupported input/code identity. */
    if(!gcn_ipl_spent || gcn_ipl_spent>maximum) {
        (void)fail(cpu);return true;
    }
    cpu->downcount-=(s64)gcn_ipl_spent;
    if(GCNLLR_FIRMWARE_ATOMIC_LIMIT && (s64)gcn_ipl_spent>room) {
        const u32 late=(u32)((s64)gcn_ipl_spent-room);
        ++late_finishes;late_cycles+=late;if(late>latest_finish)latest_finish=late;
    }
    cpu->cycle_observation_suffix=0;
    if(index<32)++profile[index].completed;
    ++calls;return true;
}
