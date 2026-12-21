/* SPDX-License-Identifier: GPL-3.0-or-later
 * Real-reset bring-up on RecompCore's native CPU and cooperating services.
 * cycle_domain/interrupts/SI and common AI/ARAM/AID use cooperating services.
 * Native dispatch with a counted interpreter fallback; no fabricated startup.
 */
#include "gcnllr/native_firmware.h"
#include "gcnllr/native_share.h"
#include <stddef.h>
#if GCNLLR_FIRMWARE_SERVICES
#include "gcnllr/firmware_services.h"
#endif
#include "gcnllr/native_module.h"
#include "gcnllr/recompcore_fallback.h"
#include "gcnllr/native_image.h"
#include "gcnllr/recompcore_peripherals.h"
#include "gcnllr/recompcore_graphics.h"
#include "gcnllr/recompcore_clock.h"
#include "gcnllr/native_ui_view.h"
#include "gcnllr/recompcore_scheduler.h"
#include "gcnllr/device_domains.h"
#include "gcnllr/recompcore_video_read.h"
#include "gcnllr/recompcore_debug.h"
#ifdef GCNLLR_NATIVE_AUDIO_HOST
#include "gcnllr/native_audio_host.h"
#endif
#include "gxruntime/aram.h"
#include "gxruntime/interrupts.h"
#include "gxruntime/si.h"
#include "gxruntime/guest_memory_dirty.h"
#include "cycle_domain.h"
#include "dispatch_loop.h"
#include "mi/mi.h"
#include "vi/vi.h"
#include "gcnllr/native_audio.h"
#ifdef GCNLLR_NATIVE_THP_VIDEO
#include "gcnllr/native_thp_video.h"
#endif
#include "dsp_input_identity.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mmio_profile.h"
#include "frame_cost.h"
#include "session_replay.h"
#ifdef GCNLLR_GBA_LINK
#include "gba_host.h"
#include "link_events.h"
#endif
/* Function-native builds define this from their generation selection. Other
 * native paths count every retired instruction. */
#ifndef GCNLLR_NATIVE_INSTRUCTION_STATE
#define GCNLLR_NATIVE_INSTRUCTION_STATE 1
#endif
#if GCNLLR_DEVELOPMENT
#include "gcnllr/recompcore_dev_rings.h"
#endif
#ifdef GCNLLR_GAME_STATE
#include "save_state.h"
enum {GCN_CHECKPOINT_BUILD_ID_SIZE=32};
extern const GcnllrNativeGxCheckpointApi* gcnllr_native_gx_get_checkpoint_api(u32 abi);
#endif
#ifdef GCNLLR_RECOMP_NETPLAY
#include "netplay.h"
#endif
#ifdef GCNLLR_RECOMP_ROLLBACK
#include "recomp_net/rb_driver.h"
#include <xxhash.h>
typedef struct GcnRollback GcnRollback;
#endif
#ifndef GCNLLR_PROTECTED_XFB_MEMORY
#define GCNLLR_PROTECTED_XFB_MEMORY 0
#endif
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
#include "backend/native_function_abi.h"
#include "native_address_space.h"
#include "gcnllr/native_rel.h"
#include "gcnllr/native_fiber.h"
#include <setjmp.h>
typedef enum {
    NATIVE_TIME_SERVICE, NATIVE_TIME_READ, NATIVE_TIME_WRITE, NATIVE_TIME_GATHER,
    NATIVE_TIME_SYSTEM, NATIVE_TIME_REPLAY, NATIVE_TIME_SHUTDOWN, NATIVE_TIME_COUNT,
} GcnNativeTimeOrigin;
#endif

#ifdef GCNLLR_FUNCTION_NATIVE_CPU
/* Idle-spin observation at generated deadline services (function_cpu.inc). */
typedef struct GcnIdleSpin {
    u64 spins,cycles,ticks,skipped;
    u64 exit_work,exit_serial,exit_ticks;
    u32 pc,msr,regs[36];
    bool armed;
} GcnIdleSpin;
#endif

typedef struct GcnNativeMachine {
    /* Generated firmware/apploader bodies use this shared first-member
     * contract through CPUState.external_user_data, including DLL views. */
    u64 ppc_native_instructions;
    CPUState fallback_cpu;
    CPUState* cpu;
    GcnNativeModule* module;
    GcnRecompcoreFirmware* firmware;
    BluewakeCycleDomain clock;
    GcnNativeScheduler scheduler;
    GcnDeviceDomains domains;
    DolInterrupts interrupts;
    GcnNativePeripherals peripherals;
#ifdef GCNLLR_GBA_LINK
    GbaHost* handhelds;
#ifdef GCNLLR_GCMB
    unsigned cartridge_ports;
#endif
    u32 blocked_local_ports; /* Unused handheld ports must not turn into pads. */
    /* Always-on Joy Bus record (recompcore_link_events.h). */
    GcnLinkEvents link_events;
    bool handheld_in_transfer;
#endif
    GcnNativeGraphics graphics;
    GcnMemoryWatch* memory_watch;
    u8 resident_flags[GCN_NATIVE_MEMORY_PAGE_COUNT];
    GcnNativeDebug* debug;
#ifdef GCNLLR_NATIVE_DEBUG
    u64 last_pause_pulse;
#endif
#ifdef GCNLLR_GAME_STATE
    u8 checkpoint_build[GCN_CHECKPOINT_BUILD_ID_SIZE];
#endif
    GcnllrNativeGxStatus host_graphics;
    GcnFrameCostRing frame_cost;
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
    DrNativeCpu function_cpu;
    GcnNativeAddressSpace function_memory;
    GcnNativeRel* function_rels;
#ifdef GCNLLR_GAME_STATE
    bool restore_function_rels;
#endif
    const GcnNativeRelSection* function_rel_sections;
    DrNativeFunction* function_entries;
    struct GcnNativeInterruptFrame* function_interrupt;
    struct GcnNativeThread* function_thread;
    struct GcnNativeThread* function_root;
    struct GcnNativeThread* function_threads;
    struct GcnNativeThread* function_retired;
    GcnNativeFibers* function_fibers;
    u64 function_switches,function_entries_run;
    u64 function_resume_events[GCN_RESUME_EVENT_COUNT];
    u64 function_resume_serial,function_resume_started;
    u64 function_resume_samples,function_resume_ticks;
    jmp_buf function_exit;
    /* The root fiber's restart point: run native code again from the published PC. */
    jmp_buf function_restart;
    /* Bit per MEM1 word: a call-return continuation point of a catalog body. */
    u32* function_points;
    u64 function_continuations,function_restarts,function_fp_deliveries;
    /* DOL entries whose live code differs from the catalog, and bound REL
     * sections withdrawn because their live code no longer verifies. */
    size_t function_invalid_entries,function_withdrawn_rel;
    u64 function_withdrawals;
    u8* function_rel_withdrawn;
    /* Bit per 4 KiB MEM1 page holding an entry of such code: only those
     * entries call the entry check (ABI 7 filter). */
    u32* function_enter_pages;
    u64 function_work;
    float ui_view_scale,ui_view_anchor,ui_view_stack[64][2];
    u32 ui_view_depth;
    u32 camera_columns,camera_rows,camera_count,camera_field;
    bool ui_view_ready;
    float copy_view_ax,copy_view_bx,copy_view_stack[8][2];
    u32 copy_view_depth;
    u64 function_debug_field;
    u64 function_waits;
    u64 function_clock_commits[NATIVE_TIME_COUNT];
    /* Always-on service and idle-spin observation (function_service_generated). */
    u64 function_services,function_generated_services,function_service_serial;
    GcnIdleSpin function_idle;
    bool function_running;
    bool function_code_dirty,function_fallback_requested;
    bool function_replay;
    bool function_scoreboard_draw;
    u8 function_vectors;
#endif
    u32 pixel_aspect_address;
    u32 controller_overrides;
    /* Gameplay Diagnostics session; see machine_session.inc. */
#ifdef GCNLLR_NATIVE_DEBUG
    u32 review_field;
#endif
    GcnSessionInput admitted,session_staged;
    bool session_has_staged,session_tick_p,session_in_tick,session_fast;
    u64 session_ns,session_ns_max,session_last_field_ticks,session_underruns;
    struct GcnSessionScript* session_script;
#if defined(GCNLLR_NATIVE_DEBUG) && defined(GCNLLR_FUNCTION_NATIVE_CPU)
    u32 keyboard_mouse_overrides;
    GcnllrKeyboardMouseInput keyboard_mouse_inputs[4];
#endif
#ifdef GCNLLR_RECOMP_NETPLAY
    GcnNetplay netplay;
    GcnNetplayView netplay_view;
    u64 netplay_view_field;
    bool netplay_overlay;
#endif
#ifdef GCNLLR_RECOMP_ROLLBACK
    GcnRollback* rollback;
    bool replaying;
#endif
    GcnNativeAudio* native_audio;
#ifdef GCNLLR_NATIVE_THP_VIDEO
    GcnThpVideo* thp_video;
#endif
    bool aram_live;
    u8 dsp_rom[8192],dsp_coef[4096];
    GcnMi mi;
    GcnVi video;
    u32 pi[16];
    u32 spr[1024];
    u8 locked_cache[0x40000];
    GcnNativeClock clock_registers;
    u64 dispatches;
    u64 native_dispatches;
    u64 native_misses,fallback_ticks,prepare_cpu[2];
    u64 scalar_class[16],scalar_quant_device;
    u64 gather_stores,gather_bytes,scalar_device,scalar_flagged;
    u64 scalar_cross,scalar_reservation,scalar_journal;
    GcnNativeFallback fallback;
    u64 unsupported_instructions;
    u64 unsupported_io;
    u64 vi_interrupts,external_interrupts,pe_finish_interrupts;
    u64 cache_flushes;
    u32 last_interrupt;
    bool vi_asserted;
    bool ai_asserted,dsp_asserted;
    bool failed;
    bool quit;
    bool bs1_transferred;
    bool title_entered;
    bool skip_bios;
    u64 firmware_xfb_generation;
    u64 frame_wait[GCN_FRAME_WAIT_OUTCOME_COUNT],frame_wait_count,frame_wait_cycles;
    u64 scanout_native_ns;
    u64 field_native_ns;
    bool firmware_gx_edge;
    u32 bs1_crc;
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
    struct { u32 caller,parent; u64 samples; } function_save_callers[32];
#endif
#if GCNLLR_DEVELOPMENT
    /* Always-on development rings; see recompcore_dev_rings.h. */
    GcnDevCounterRing dev_counters;
    GcnExceptionRing dev_exceptions;
    GcnMissTable dev_misses;
    GcnMissSite* dev_miss_current;
    u64 dev_enters,dev_function_services,dev_frame_slot_waits,dev_timebase_waits;
    u32 dev_entries[GCN_DEV_ENTRY_HISTORY];
    u32 dev_entry_cursor;
    bool dev_miss_active,dev_exception_recorded;
#endif
    /* Every build: each newly interpreted address is reported once and
     * appended to the session's interpreter manifest. */
    struct {
        u32* addresses;
        size_t capacity,count;
        FILE* file;
        bool unavailable,interpreting;
    } interpreted;
} GcnNativeMachine;
_Static_assert(offsetof(GcnNativeMachine,ppc_native_instructions)==0,"Generated native retirement counter must be the first host member");
static GcnNativeMachine machine;
#if GCNLLR_HLE_BOOT
#include "disc_boot.inc"
#endif
static bool services_observe(GcnNativeMachine*,u32);
static bool memory_prepare(void* user,u32 offset,u32 size,bool writing) {
    GcnNativeMachine* m=user;
    ++m->prepare_cpu[writing];
    if(gcn_native_graphics_prepare_memory(&m->graphics,offset,size,writing))return true;
    m->failed=true;
    if(m->cpu)m->cpu->exception|=PPC_EXC_PROGRAM;
    return false;
}
#ifdef GCNLLR_NATIVE_APPLOADER
extern GcnNativeImage* gcn_native_apploader_images(u32* count);
#endif
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
static void function_code_written(GcnNativeMachine*,u32,u32);
#endif
static void image_written(void* user,u32 address,u32 size) {
    GcnNativeMachine* m=user;
    if(m)gcn_native_module_invalidate(m->module,address,size);
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
    if(m)function_code_written(m,address,size);
#endif
#ifdef GCNLLR_NATIVE_APPLOADER
    u32 count;GcnNativeImage* images=gcn_native_apploader_images(&count);
    for(u32 i=0;i<count;i++)gcn_native_image_invalidate(images+i,address,size);
#else
    (void)address;(void)size;
#endif
}
static bool image_writing(void* user,u32 address,u32 size) {
    GcnNativeMachine* m=user;
    if(!memory_prepare(m,address&0x1fffffffu,size,true) ||
       !gcn_native_module_prepare_write(m->module,address,size) ||
       !gcn_memory_watch_prepare_write(m->memory_watch,address&0x1FFFFFFFu,size)) {
        m->failed=true;return false;
    }
    return true;
}
static bool dma_memory_written(void* user,u32 offset,u32 size) {
    GcnNativeMachine* m=user;CPUState* cpu=m->cpu;
    if(!cpu || offset>cpu->ram_size || size>cpu->ram_size-offset ||
       !gcn_memory_watch_prepare_write(m->memory_watch,offset,size)) {
        m->failed=true;if(cpu)cpu->exception|=PPC_EXC_PROGRAM;return false;
    }
    /* The caller prepares GPU memory before this sized, pre-write effect.
     * Capture old bytes before any HLE/DMA store and revoke native code and
     * the matching 32-byte reservation, including interior overlap. */
    if(g_mem_write_journal && size)g_mem_write_journal(offset,size,g_mem_write_journal_user);
    image_written(m,offset,size);
    const u32 reserved=(cpu->reserve_addr&0x1fffffffu)&~31u;
    if(cpu->reserve_valid && size && (u64)offset<(u64)reserved+32u && reserved<(u64)offset+size)
        cpu->reserve_valid=false;
    if(size)dol_guest_memory_dirty_mark(offset,size);
    return true;
}
#if defined(GCNLLR_FUNCTION_NATIVE_CPU) || defined(GCNLLR_NATIVE_DEBUG) || (defined(GCNLLR_NATIVE_RENDERER) && !defined(GCNLLR_SOFTWARE_GRAPHICS))
static bool host_write_ram(GcnNativeMachine* m,u32 offset,const u8* data,u32 size) {
    if(m->failed || !image_writing(m,offset,size) || !dma_memory_written(m,offset,size))return false;
    memcpy(m->cpu->ram+offset,data,size);
    return true;
}
#endif
static bool audio_ok(GcnNativeMachine* m) {
    if(m->native_audio && !gcn_native_audio_stats(m->native_audio).failed)return true;
    m->failed=true;if(m->cpu)m->cpu->exception|=PPC_EXC_PROGRAM;return false;
}
static void audio_stop(GcnNativeMachine* m) {
    if(!m->native_audio)return;
    u64 ignored=0;
    (void)gcn_native_audio_read(m->native_audio,0xCC00500Au,2,&ignored);
    (void)audio_ok(m);
    gcn_native_audio_destroy(m->native_audio);m->native_audio=NULL;
}
static void cache_control(CPUState* cpu,u8 operation,u32 address,u32 cia) {
    (void)cpu;(void)cia;
    if(operation==PPC_CACHE_DCBST || operation==PPC_CACHE_DCBF) {
        ((GcnNativeMachine*)cpu->external_user_data)->cache_flushes++;
        dol_guest_memory_flush_mark(address&~31u,32);
    }
    if(operation==PPC_CACHE_ICBI)image_written(cpu->external_user_data,address&~31u,32);
}
static bool module_boundary(void* user,CPUState* cpu,u32 address) {
    (void)address;
    GcnNativeMachine* m=user;
    if(m->failed || cpu->exception || ((cpu->msr&PPC_MSR_EE) &&
        (m->clock_registers.decrementer_pending || dol_interrupts_external_pending(&m->interrupts))))return true;
    return false;
}
/* Relative to the committed common device cursor, not guest TB. Keeping
 * the existing VI/SI, DSP/PCM/ARAM/AID and pending-GPU deadline group makes
 * each device event visible before the generated body can pass it. */
static u64 device_deadline(void* user,u64 cursor) {
    GcnNativeMachine* m=user;
    u64 distance=gcn_vi_deadline_distance(&m->video,cursor);
    const u64 audio=gcn_native_audio_deadline(m->native_audio);if(audio<distance)distance=audio;
    const u64 disc=gcn_native_peripherals_deadline(&m->peripherals,cursor);if(disc<distance)distance=disc;
    const u64 serial=gcn_native_peripherals_si_deadline(&m->peripherals,cursor);if(serial<distance)distance=serial;
    if(gcn_native_graphics_service_needed(&m->graphics)) {
        const u64 gpu=m->graphics.elapsed<12288u?12288u-m->graphics.elapsed:1u;
        if(gpu<distance)distance=gpu;
    }
    return distance;
}
static bool scheduler_barrier(GcnNativeMachine* m) {
#if GCNLLR_INDEPENDENT_SERVICES
    return services_observe(m,GCN_DOMAIN_ALL);
#else
    if(m->failed || !gcn_native_scheduler_barrier(&m->scheduler,m->clock.absolute_cycles)) {
        m->failed=true;m->cpu->exception|=PPC_EXC_PROGRAM;return false;
    }
    return true;
#endif
}
static u64 machine_device_deadline(GcnNativeMachine* m) {
    u64 distance=gcn_native_clock_deadline(&m->clock_registers);
    const u64 devices=
#if GCNLLR_INDEPENDENT_SERVICES
        gcn_domains_deadline(&m->domains,m->clock.absolute_cycles);
#else
        gcn_native_scheduler_deadline(&m->scheduler,m->clock.absolute_cycles);
#endif
    if(devices<distance)distance=devices;
    return distance;
}
static u64 deadline(const CPUState* cpu,void* user) {
    GcnNativeMachine* m=user;
    const u64 distance=machine_device_deadline(m);
    if(module_boundary(m,(CPUState*)cpu,cpu->pc))return 1u;
    return distance;
}
static int boot_dispatch(CPUState* cpu,u32 address) {
    (void)address;
#ifdef GCNLLR_NATIVE_APPLOADER
    u32 count;GcnNativeImage* images=gcn_native_apploader_images(&count);
    for(u32 i=0;i<count;i++)if(gcn_native_image_call(images+i,cpu))return 1;
#endif
#if GCNLLR_FIRMWARE_CPU_MODULE
    if(!machine.title_entered) {
#if GCNLLR_FIRMWARE_NATIVE_GX && !GCNLLR_FIRMWARE_INLINE_GX
        /* Continue within this same native turn after an accelerated call.
         * Service deadlines still bound it; a GX call alone must not run the
         * full machine scheduler. Boundary predicates never retire code. */
        for(;;) {
            const bool handled=gcn_firmware_native_gx_call(cpu,cpu->pc);
            if(handled && (module_boundary(&machine,cpu,cpu->pc) ||
               (cpu->cycle_budget>0 && cpu->downcount<=-cpu->cycle_budget)))return 1;
            machine.firmware_gx_edge=false;
            const int native=gcn_native_module_firmware_call(machine.module);
            if(native<0){machine.failed=true;return 1;}
            if(native && machine.firmware_gx_edge)continue;
            if(native || handled)return 1;
            break;
        }
#else
        const int native=gcn_native_module_firmware_call(machine.module);
        if(native<0){machine.failed=true;return 1;}
        if(native)return 1;
#endif
    }
#endif
#if GCNLLR_HLE_BOOT
    return disc_boot_stub(cpu);
#else
    return !machine.title_entered && gcn_native_firmware_dispatch(cpu);
#endif
}
static bool boot_boundary(void* user,CPUState* cpu,u32 address) {
    /* Return to the selected provider at its handoff address. */
#if GCNLLR_HLE_BOOT
    return address==DISC_BOOT_RETURN || module_boundary(user,cpu,address);
#else
    return address==0x81300000u || module_boundary(user,cpu,address);
#endif
}
#if GCNLLR_FIRMWARE_NATIVE_GX && !GCNLLR_FIRMWARE_INLINE_GX
static bool firmware_boundary(void* user,CPUState* cpu,u32 address) {
    if(boot_boundary(user,cpu,address))return true;
    GcnNativeMachine* m=user;
    m->firmware_gx_edge=!m->title_entered && gcn_firmware_native_gx_entry(address);
    return m->firmware_gx_edge;
}
#endif
/* Same observation contract as the ordinary gather MMIO path. The donor
 * drains its byte batch before other hardware access, edges and host returns. */
static void module_gather_word(u64 value,u8 size) {
    if(machine.failed)return;
    if(!gcn_native_graphics_write(&machine.graphics,0xCC008000u,size,value) || machine.graphics.failed)machine.failed=true;
#if GCNLLR_INDEPENDENT_SERVICES
    gcn_domains_changed(&machine.domains,GCN_DOMAIN_GPU);
#endif
}
static void module_gather_bytes(const u8* bytes,u32 size) {
    if(!machine.failed && !gcn_native_graphics_gather_bytes(&machine.graphics,bytes,size))machine.failed=true;
#if GCNLLR_INDEPENDENT_SERVICES
    gcn_domains_changed(&machine.domains,GCN_DOMAIN_GPU);
#endif
}
#if GCNLLR_FIRMWARE_SERVICES
static bool firmware_service_write(void* user,CPUState* cpu,u32 address,u32 size) {
    GcnNativeMachine* m=user;
    if(cpu!=m->cpu || !image_writing(m,address,size))return false;
    image_written(m,address,size);dol_guest_memory_dirty_mark(address,size);return true;
}
#if GCNLLR_FIRMWARE_SPANS
static bool firmware_service_prepare(void* user,CPUState* cpu,u32 address,u32 size) {
    GcnNativeMachine* m=user;const u32 offset=address&0x1fffffffu;
    if(cpu!=m->cpu || m->failed || m->graphics.failed || !cpu->ram ||
       offset>cpu->ram_size || size>cpu->ram_size-offset)return false;
    /* The native CPU and graphics owner share this pending-page map. Do not
     * repeat the resident interval scan when no GPU bytes need preserving. */
    if((gcn_native_memory_pending_range(offset,size) && !memory_prepare(m,offset,size,true)) ||
       !gcn_native_module_prepare_write(m->module,address,size) ||
       !gcn_memory_watch_prepare_write(m->memory_watch,offset,size))return false;
    return true;
}
static bool firmware_service_commit(void* user,CPUState* cpu,u32 address,u32 size) {
    GcnNativeMachine* m=user;
    if(cpu!=m->cpu)return false;
    image_written(m,address,size);dol_guest_memory_dirty_mark(address,size);return true;
}
#endif
static bool firmware_service_fifo(void* user,CPUState* cpu,const u8* bytes,u32 size) {
    GcnNativeMachine* m=user;
    if(cpu!=m->cpu || !m->graphics.renderer)return false;
    module_gather_bytes(bytes,size);return !m->failed;
}
#endif
#ifdef GCNLLR_GBA_LINK
static void handheld_report(GcnNativeMachine*);
#endif
static void machine_cpu_free(GcnNativeMachine* m) {
#ifdef GCNLLR_GBA_LINK
    handheld_report(m);
    gba_host_destroy(m->handhelds);
    m->handhelds=NULL;
#endif
#if GCNLLR_FIRMWARE_CPU_MODULE
    fprintf(stderr,"[system-firmware-module] native_calls=%llu owner_handoffs=%llu\n",
        (unsigned long long)gcn_native_module_firmware_calls(m->module),
        (unsigned long long)gcn_native_module_firmware_turns(m->module));
#endif
#if GCNLLR_FIRMWARE_SERVICES
#if GCNLLR_LOCAL_FIRMWARE_SERVICES
    const GcnFirmwareServicesApi* local_services=gcn_native_module_services(m->module);
    fprintf(stderr,"[system-firmware-services] provider=module-native calls=%llu failed=%u\n",
        (unsigned long long)(local_services?local_services->calls():0),local_services?local_services->failed():1);
#else
    fprintf(stderr,"[system-firmware-services] calls=%llu failed=%u\n",
        (unsigned long long)gcn_firmware_services_calls(),gcn_firmware_services_failed());
#endif
#endif
    /* Any final DSP work can observe GPU-owned bytes. Stop it while the
     * renderer, MEM1 and module invalidation callbacks are still alive. */
    audio_stop(m);
    if(m->graphics.renderer || m->graphics.resident)gcn_native_graphics_stop(&m->graphics);
    if(m->graphics.memory_guards) {
        fprintf(stderr,"[system-memory] guest alias protection restoration failed\n");
        m->failed=true;return;
    }
    gcn_native_memory_bind(NULL,NULL,NULL);
    if(m->module)gcn_native_module_memory(m->module,NULL,NULL);
    if(m->memory_watch) {
        const GcnMemoryWatchStats s=gcn_memory_watch_stats(m->memory_watch);
        fprintf(stderr,"[system-memory-cache] queries=%llu write-faults=%llu rearms=%llu pages=%u disabled=%u\n",
            (unsigned long long)s.queries,(unsigned long long)s.write_faults,(unsigned long long)s.rearms,s.watched_pages,s.disabled);
        if(!gcn_memory_watch_close(m->memory_watch)) {
            fprintf(stderr,"[system-memory-cache] protection restoration failed\n");m->failed=true;return;
        }
        m->memory_watch=NULL;
    }
    if(m->module) {gcn_native_module_close(m->module);m->module=NULL;}
    else if(m->cpu) {
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
        if(m->function_memory.base)m->cpu->ram=NULL;
        gcn_native_address_space_close(&m->function_memory);
#endif
        cpu_free(m->cpu);
    }
    m->cpu=NULL;
    if(m->aram_live) {aram_free();m->aram_live=false;}
#ifdef GCNLLR_NATIVE_AUDIO_HOST
    gcn_native_audio_host_stop();
#endif
}
#ifdef GCNLLR_NATIVE_RENDERER
extern const GcnllrNativeGxApi* gcnllr_native_gx_get_api(u32 abi);
#ifndef GCNLLR_SOFTWARE_GRAPHICS
extern int gcnllr_native_gx_gamecube_input(u32 abi,GcnllrGameCubeInput* output);
extern int gcnllr_native_gx_keyboard_mouse(u32 port,u32 consume,GcnllrKeyboardMouseInput* output);
extern int gcnllr_native_gx_resize_window(u32 width,u32 height);
extern void gcnllr_native_gx_scanout_timing(u64 native_ns);
extern int gcnllr_native_gx_request_present(void);
extern int gcnllr_native_gx_take_present(const u8** rgba,u32* width,u32* height);
#ifdef GCNLLR_NATIVE_DEBUG
extern int gcnllr_native_gx_fullscreen(int enabled);
#endif
#ifdef GCNLLR_RECOMP_NETPLAY
extern void gcnllr_native_gx_scanout_view(u32 x,u32 y,u32 columns,u32 rows,
                                        u32 aspect_width,u32 aspect_height,u32 trim_lines);
extern int gcnllr_native_gx_overlay_layout(u32 columns,u32 rows,u32 slots,u32 width,u32 height,float aspect);
extern int gcnllr_native_gx_overlay_split(float split,float shift);
extern int gcnllr_native_gx_view_framing(float scale,float anchor_x,float anchor_y);
#endif
extern int gcnllr_native_gx_ui_transform(float sx,float sy,float ax,float ay);
extern void gcnllr_native_gx_interpolation_views(u32 columns,u32 rows,u32 views);
extern void gcnllr_native_gx_artwork_bounds(float fraction);
extern int gcnllr_native_gx_copy_view(float ax,float bx);
#endif
#endif
#ifdef GCNLLR_SOFTWARE_GRAPHICS
#include "provider.h"
#include "sdl_display.h"
#endif

#include "machine_session.inc"

/* Host pads for every port without a development override. */
static void host_pads_into(GcnNativeMachine* m,GcnSessionInput* input) {
    GcnSessionInput scripted;
    if(session_script_pads(m,&scripted)) {
        for(u32 port=0;port<GCN_SI_CHANNELS;port++) {
            const u32 bit=1u<<port;
            if(m->controller_overrides&bit)continue;
            input->port[port]=scripted.port[port];
            input->connected=(input->connected&~bit)|(scripted.connected&bit);
        }
        return;
    }
#if defined(GCNLLR_NATIVE_RENDERER) && !defined(GCNLLR_SOFTWARE_GRAPHICS)
    GcnllrGameCubeInput host;
    if (gcnllr_native_gx_gamecube_input(GCNLLR_GAMECUBE_INPUT_ABI,&host)) {
        for (u32 port=0;port<GCN_SI_CHANNELS;port++) {
            const u32 bit=1u<<port;
            if (!(m->controller_overrides&bit))
                session_set_port(input,port,(host.connected&bit) ? &host.ports[port]:NULL,false);
        }
        return;
    }
#endif
    if (!(m->controller_overrides&1u)) session_set_port(input,0,&m->host_graphics.pad,true);
}

/* Local host pads enter at the field-edge admission (tick F). */
#ifdef GCNLLR_GBA_LINK
#include "../gba/link.inc"
#ifdef GCNLLR_READER
extern bool gcn_reader_input(unsigned,int*);
extern int gcn_reader_load(const char*,u8*,unsigned,char*,unsigned,char*,unsigned);
#if GCNLLR_DEVELOPMENT
static bool reader_card(void* user,const char* path) {
    return gba_host_reader_card(((GcnNativeMachine*)user)->handhelds,path);
}
static int reader_control(void* user,unsigned action,u8* pixels) {
    GbaHost* reader=((GcnNativeMachine*)user)->handhelds;
    if (!reader) return -1;
    if (action==1) return gba_host_reader_scan(reader);
    if (action==2) return gba_host_reader_capture(reader,pixels);
    return gba_host_reader_ready(reader) ? (int)gba_host_reader_strip(reader) : 0;
}
#endif
#endif
#endif
#ifdef GCNLLR_NETPLAY_FIELD_INPUT
static void netplay_pads(GcnNativeMachine* m);
#endif
static void apply_host_pads(GcnNativeMachine* m) {
#ifdef GCNLLR_RECOMP_NETPLAY
    if(gcn_netplay_active(&m->netplay)) {
#ifdef GCNLLR_NETPLAY_FIELD_INPUT
        // Linked input is consumed by the handhelds every field, even
        // while the title is not polling GameCube controllers.
        if(m->title_entered && !m->failed && !m->quit)netplay_pads(m);
#endif
        return;
    }
#endif
    GcnSessionInput input=m->admitted;
    host_pads_into(m,&input);
    admit_pads(m,'F',&input);
}

#ifdef GCNLLR_RECOMP_NETPLAY
static void netplay_pump_host(GcnNativeMachine* m) {
    m->graphics.renderer->status(&m->host_graphics);
    m->failed|=m->host_graphics.failed;
    m->quit|=m->host_graphics.quit;
#ifdef GCNLLR_NATIVE_DEBUG
    // A field-input wait runs inside device service. Debug state reads
    // require a device barrier, so leave requests queued until the next
    // outer debug pump. Keep servicing the renderer and network here.
    if(m->debug && !m->scheduler.servicing && !m->domains.active) {
        gcn_native_debug_pump(m->debug);
        m->quit|=gcn_native_debug_quit(m->debug);
    }
#endif
}

static bool netplay_wait_for_start(GcnNativeMachine* m) {
    while(!m->failed && !m->quit) {
        const int status=gcn_netplay_ready(&m->netplay);
        if(status<0) {
            m->failed=true;
            return false;
        }
        if(status>0)return true;
        netplay_pump_host(m);
        gcn_netplay_wait(&m->netplay);
    }
    return false;
}

static void netplay_sample_host(GcnNativeMachine* m) {
    GcnNetplay* net=&m->netplay;
    net->local_mouse_enabled=false;
    if(!net->local_override) {
        GcnllrGameCubeInput input;
        net->local_pad=gcn_netplay_neutral_pad();
        /* Hidden scenarios sample only our own port. Remote controls must
         * still arrive through the ordinary session and admission path. */
        if(m->session_script && m->session_script->hidden_match) {
            const unsigned port=net->ports[net->local_slot];
            const GcnSessionInput* pads=&m->session_script->input;
            if(pads->connected&(1u<<port)) {
                const GcnSessionPad* pad=&pads->port[port];
                net->local_pad.buttons=pad->buttons;
                net->local_pad.stick_x=pad->stick_x;
                net->local_pad.stick_y=pad->stick_y;
                net->local_pad.substick_x=pad->substick_x;
                net->local_pad.substick_y=pad->substick_y;
                net->local_pad.trigger_l=pad->trigger_l;
                net->local_pad.trigger_r=pad->trigger_r;
            }
            return;
        }
        if(gcnllr_native_gx_gamecube_input(GCNLLR_GAMECUBE_INPUT_ABI,&input) &&
           (input.connected&1u)) {
            net->local_pad=input.ports[0];
            net->local_mouse_enabled=gcnllr_native_gx_keyboard_mouse(0,
                GCNLLR_MOUSE_TAKE_AIM|GCNLLR_MOUSE_TAKE_VISOR|GCNLLR_MOUSE_NO_ACTIVATE,
                &net->local_mouse)!=0;
        }
    }
}

#ifndef GCNLLR_RECOMP_ROLLBACK
static void netplay_pads(GcnNativeMachine* m) {
    GcnNetplay* net=&m->netplay;
    if(!net->input_playback)netplay_sample_host(m);
    const GcnFramePhase previous=gcn_frame_phase(&m->frame_cost,GCN_FRAME_NETPLAY);
    int admission=gcn_netplay_admit(net);
    while(admission==0 && !m->failed && !m->quit) {
        netplay_pump_host(m);
        gcn_netplay_wait(net);
        admission=gcn_netplay_admit(net);
    }
    gcn_frame_phase(&m->frame_cost,previous);
    if(admission==GCN_NETPLAY_PEER_LEFT)m->quit=true;
    else if(admission<0)m->failed=true;
    if(admission!=1)return;
    /* Playback supplies all seats at this same admission boundary. */
    GcnSessionInput input=m->admitted;
    for(u32 slot=0;slot<net->count;slot++)
        session_set_port(&input,net->ports[slot],&net->pads[slot],false);
#ifdef GCNLLR_NETPLAY_FIELD_INPUT
    admit_pads(m,'F',&input);
#else
    admit_pads(m,'P',&input);
#endif
    gcn_netplay_advance(net);
}
#endif
#endif

static void peripheral_irqs(GcnNativeMachine* m) {
    dol_interrupts_set_source(&m->interrupts,DOL_PI_CAUSE_DI,dol_di_interrupt_pending(&m->peripherals.di));
    dol_interrupts_set_source(&m->interrupts,DOL_PI_CAUSE_SI,gcn_native_peripherals_si_pending(&m->peripherals));
}
static void si_poll(void* user, u32 halfline, int field) {
    GcnNativeMachine* m=user;
    gcn_native_peripherals_beam_poll(&m->peripherals,halfline,field);peripheral_irqs(m);
}
#if defined(GCNLLR_NATIVE_RENDERER) && !defined(GCNLLR_SOFTWARE_GRAPHICS)
static bool update_pixel_aspect(GcnNativeMachine* m,u32 scanout_width,u32 scanout_height) {
#ifdef GCNLLR_RECOMP_ROLLBACK
    if(gcn_netplay_active(&m->netplay))return true;
#endif
    if(!m->pixel_aspect_address || !m->title_entered || !scanout_width || !scanout_height)return true;
    const float ratio=dr_native_ui_view_pixel_aspect(scanout_width,scanout_height);
    if(ratio<=0.f)return true;
    u32 word;
    memcpy(&word,&ratio,sizeof(word));
    const u8 data[]={(u8)(word>>24),(u8)(word>>16),(u8)(word>>8),(u8)word};
    const u32 offset=m->pixel_aspect_address&0x1fffffffu;
    if(offset>m->cpu->ram_size || sizeof(data)>m->cpu->ram_size-offset)return false;
    u8* target=m->cpu->ram+offset;
    if(!gcn_native_memory_prepare_pointer(m->cpu->ram,m->cpu->ram_size,target,sizeof(data),false))
        return false;
    return !memcmp(target,data,sizeof(data)) || host_write_ram(m,offset,data,sizeof(data));
}
#endif

static const char* interpreted_reason(u32 reason) {
    switch(reason) {
    /* DrNativeMiss values; 255 is a dispatch with no native entry. */
    case 0:return "instruction";
    case 1:return "target";
    case 2:return "code";
    case 3:return "fp-state";
    default:return "dispatch";
    }
}

static bool interpreted_insert(GcnNativeMachine* m,u32 address) {
    /* Open addressing over nonzero canonical addresses; grows at half load. */
    if(m->interpreted.count*2u>=m->interpreted.capacity) {
        const size_t capacity=m->interpreted.capacity ? m->interpreted.capacity*2u : 256u;
        u32* table=calloc(capacity,sizeof(*table));
        if(!table)return false;
        for(size_t i=0;i<m->interpreted.capacity;++i) {
            const u32 value=m->interpreted.addresses[i];
            if(!value)continue;
            size_t slot=(value*2654435761u)&(capacity-1u);
            while(table[slot])slot=(slot+1u)&(capacity-1u);
            table[slot]=value;
        }
        free(m->interpreted.addresses);
        m->interpreted.addresses=table;
        m->interpreted.capacity=capacity;
    }
    size_t slot=(address*2654435761u)&(m->interpreted.capacity-1u);
    while(m->interpreted.addresses[slot]) {
        if(m->interpreted.addresses[slot]==address)return false;
        slot=(slot+1u)&(m->interpreted.capacity-1u);
    }
    m->interpreted.addresses[slot]=address;
    ++m->interpreted.count;
    return true;
}

/* Native execution handed the guest to the interpreter at `target`. The
 * first time an address is interpreted it gets one log line and one manifest
 * entry, in player builds too; the manifest is a small append-only file. */
static void interpreter_entered(GcnNativeMachine* m,u32 site,u32 target,u32 reason) {
    m->interpreted.interpreting=true;
    if(!interpreted_insert(m,target|1u))return;
    fprintf(stderr,"[system-interpreter] first interpreted entry pc=%08X site=%08X reason=%s\n",
            target,site,interpreted_reason(reason));
    if(!m->interpreted.file && !m->interpreted.unavailable) {
        const char* path=getenv("GCNLLR_INTERPRETER_MANIFEST");
        if(!path || !*path)path="interpreter.jsonl";
        m->interpreted.file=fopen(path,"a");
        if(!m->interpreted.file) {
            m->interpreted.unavailable=true;
            fprintf(stderr,"[system-interpreter] cannot open the interpreter manifest %s; continuing\n",path);
        }
    }
    if(m->interpreted.file) {
        fprintf(m->interpreted.file,"{\"pc\":\"0x%08X\",\"site\":\"0x%08X\",\"reason\":\"%s\",\"field\":%llu}\n",
                target,site,interpreted_reason(reason),(unsigned long long)gcn_vi_get_field_count());
        fflush(m->interpreted.file);
    }
}

#if GCNLLR_DEVELOPMENT
#define GCN_DEV(statement) do { statement; } while(0)
static u32 dev_word(GcnNativeMachine* m,u32 offset) {
    CPUState* cpu=m->cpu;
    if(!cpu || offset>cpu->ram_size || cpu->ram_size-offset<4u)return 0;
    const u8* p=cpu->ram+offset;
    if(!gcn_native_memory_prepare_pointer(cpu->ram,cpu->ram_size,p,4,false))return 0;
    return (u32)p[0]<<24|(u32)p[1]<<16|(u32)p[2]<<8|p[3];
}

/* Record one exception entry with the registers it was taken from. */
static void dev_exception(GcnNativeMachine* m,GcnExceptionPath path,u32 address,u32 r1,u32 r3,u32 lr) {
    CPUState* cpu=m->cpu;
    GcnExceptionRing* ring=&m->dev_exceptions;
    GcnExceptionEvent event={.serial=++ring->count,.cycles=m->clock.absolute_cycles,
        .field=gcn_vi_get_field_count(),.vector=address&0x1fffu,.pc=address,.srr0=cpu->srr0,
        .srr1=cpu->srr1,.msr=cpu->msr,.r1=r1,.r3=r3,.lr=lr,.thread=dev_word(m,0xe4u),
        .context=dev_word(m,0xd4u),.exception=cpu->exception,.path=(u32)path};
    const u32 count=m->dev_entry_cursor<GCN_DEV_ENTRY_HISTORY ? m->dev_entry_cursor:GCN_DEV_ENTRY_HISTORY;
    for(u32 i=0;i<count;++i)
        event.entries[i]=m->dev_entries[(m->dev_entry_cursor-count+i)%GCN_DEV_ENTRY_HISTORY];
    event.entry_count=count;
    ring->all[(event.serial-1u)%GCN_EXCEPTION_RING]=event;
    const u32 vector=(event.vector>>8)%GCN_EXCEPTION_VECTORS;
    ++ring->by_vector[vector][path];
    if(vector!=0x5u && vector!=0x9u && vector!=0xcu)
        ring->rare[ring->rare_count++%GCN_EXCEPTION_RARE_RING]=event;
    /* These paths leave the exception pending for the machine loop, which
     * must not record it a second time as an interpreter entry. */
    if(path==GCN_EXCEPTION_RI_FALLBACK || path==GCN_EXCEPTION_NATIVE_FALLBACK)
        m->dev_exception_recorded=true;
}

static GcnMissSite* dev_miss_site(GcnMissTable* table,u32 site,u32 target,u32 reason) {
    u32 hash=target*0x9e3779b1u^site*0x85ebca77u^reason*0xc2b2ae3du;
    hash^=hash>>15;
    for(u32 probe=0;probe<32u;++probe) {
        GcnMissSite* slot=&table->slots[(hash+probe)&(GCN_MISS_TABLE-1u)];
        if(slot->used) {
            if(slot->site==site && slot->target==target && slot->reason==reason)return slot;
            continue;
        }
        if(table->used>=GCN_MISS_TABLE*3u/4u)return NULL;
        *slot=(GcnMissSite){.site=site,.target=target,.reason=reason,.used=1};
        ++table->used;
        return slot;
    }
    return NULL;
}

/* A native-to-interpreter transition; reason 255 is a dispatch with no entry. */
static void dev_miss_begin(GcnNativeMachine* m,u32 site,u32 target,u32 reason) {
    GcnMissSite* slot=dev_miss_site(&m->dev_misses,site,target,reason);
    if(slot)++slot->events;else ++m->dev_misses.overflow_events;
    m->dev_miss_current=slot;
    m->dev_miss_active=true;
}

static void dev_miss_instructions(GcnNativeMachine* m,u32 pc,u64 count) {
    if(!m->dev_miss_active)dev_miss_begin(m,pc,pc,255u);
    if(m->dev_miss_current)m->dev_miss_current->instructions+=count;
    else m->dev_misses.overflow_instructions+=count;
}

static void dev_counters_publish(GcnNativeMachine* m,u64 field) {
    GcnDevCounters now={.native_instructions=m->ppc_native_instructions,
        .interpreted_instructions=m->fallback.instructions,.dispatches=m->dispatches,
        .native_dispatches=m->native_dispatches,.misses=m->native_misses,
        .function_services=m->dev_function_services,.enters=m->dev_enters,
        .frame_slot_waits=m->dev_frame_slot_waits,.timebase_waits=m->dev_timebase_waits,
        .exceptions=m->dev_exceptions.count};
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
    now.continuations=m->function_continuations;now.restarts=m->function_restarts;
    now.fp_deliveries=m->function_fp_deliveries;
#endif
#if GCNLLR_INDEPENDENT_SERVICES
    now.scheduler_credits=m->domains.credits;
    for(unsigned i=0;i<sizeof(m->domains.services)/sizeof(*m->domains.services);++i)
        now.scheduler_services+=m->domains.services[i];
#else
    now.scheduler_credits=m->scheduler.credits;now.scheduler_services=m->scheduler.services;
#endif
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
    now.native_instructions+=m->function_cpu.instructions;
    _Static_assert(NATIVE_TIME_COUNT<=sizeof(now.clock_commits)/sizeof(*now.clock_commits),"clock origins");
    for(unsigned i=0;i<NATIVE_TIME_COUNT;++i)now.clock_commits[i]=m->function_clock_commits[i];
#endif
    memcpy(now.frame_wait,m->frame_wait,sizeof(now.frame_wait));
    GcnDevCounterRing* ring=&m->dev_counters;
    GcnDevCounterSample* sample=&ring->samples[field%GCN_FRAME_COST_CAPACITY];
    const u64* after=(const u64*)&now;const u64* before=(const u64*)&ring->cursor;
    u64* delta=(u64*)&sample->delta;
    _Static_assert(sizeof(GcnDevCounters)%sizeof(u64)==0,"counter layout");
    for(size_t i=0;i<sizeof(GcnDevCounters)/sizeof(u64);++i)delta[i]=after[i]-before[i];
    sample->field=field;
    ring->cursor=now;
    ring->last_field=field;
}
#else
#define GCN_DEV(statement) do { } while(0)
#endif

static bool field_scanout_visible(const GcnNativeMachine* m) {
    return !m->skip_bios || (m->title_entered && m->graphics.xfb_generation!=m->firmware_xfb_generation);
}

/* Guest-visible GX work keeps its retrace-boundary position: copy publication,
 * PE finish/token interrupts, the blocking renderer's drain, the pixel-aspect
 * guest write and the hidden-firmware drain happen here exactly as they did
 * when the boundary also presented. Only XFB sampling and the host present
 * move to the active-video scanout below. */
static void field_service(GcnNativeMachine* m) {
    const GcnFramePhase previous=gcn_frame_phase(&m->frame_cost,GCN_FRAME_FIELD_SERVICE);
    u32 address,width,height,stride;
    if (gcn_vi_xfb_info(&address,&width,&height,&stride) && field_scanout_visible(m)) {
        if(!gcn_native_graphics_service_display(&m->graphics))m->failed=true;
#if defined(GCNLLR_NATIVE_RENDERER) && !defined(GCNLLR_SOFTWARE_GRAPHICS)
        if(!m->failed && !update_pixel_aspect(m,width,height))m->failed=true;
#endif
    } else if(m->skip_bios && !m->title_entered) {
        /* Retire device work and preserve copy/PE side effects during the
         * hidden firmware fields. Only the host scanout is skipped. */
        if(!gcn_native_graphics_drain(&m->graphics))m->failed=true;
    }
    gcn_frame_phase(&m->frame_cost,previous);
}

/* Cumulative stage counters for the frame ring (published per field). */
static void stage_counters(GcnNativeMachine* m,GcnFrameStageCounters* s) {
    const GcnllrNativeGxStatus* gx=&m->host_graphics;
    s->phase_switches=m->frame_cost.phase_switches;
    s->efb_peeks=m->graphics.efb_peeks;
    s->efb_peek_downloads=m->graphics.efb_peek_downloads;
    s->efb_peek_download_bytes=m->graphics.efb_peek_download_bytes;
    s->deferred_batches=m->graphics.deferred_batches;
    s->deferred_points=m->graphics.deferred_points;
    s->deferred_results=m->graphics.deferred_results;
    s->deferred_late=m->graphics.deferred_late;
    s->scalar_quant_device=m->scalar_quant_device;
    s->scalar_device_0=m->scalar_class[0];
    s->scalar_device_1=m->scalar_class[1];
    s->scalar_device_2=m->scalar_class[2];
    s->scalar_device_3=m->scalar_class[3];
    s->scalar_device_4=m->scalar_class[4];
    s->scalar_device_5=m->scalar_class[5];
    s->scalar_device_6=m->scalar_class[6];
    s->scalar_device_7=m->scalar_class[7];
    s->scalar_device_8=m->scalar_class[8];
    s->scalar_device_9=m->scalar_class[9];
    s->scalar_device_a=m->scalar_class[10];
    s->scalar_device_b=m->scalar_class[11];
    s->scalar_device_c=m->scalar_class[12];
    s->scalar_device_d=m->scalar_class[13];
    s->scalar_device_e=m->scalar_class[14];
    s->scalar_device_f=m->scalar_class[15];
    s->gather_reject_pages=m->graphics.gather_reject[0];
    s->gather_reject_link=m->graphics.gather_reject[1];
    s->gather_reject_read=m->graphics.gather_reject[2];
    s->gather_reject_breakpoint=m->graphics.gather_reject[3];
    s->gather_reject_pending=m->graphics.gather_reject[4];
    s->gather_reject_align=m->graphics.gather_reject[5];
    s->gather_reject_bounds=m->graphics.gather_reject[6];
    s->gather_reject_pointer=m->graphics.gather_reject[7];
    s->gather_reject_base=m->graphics.gather_reject[8];
    s->gather_reject_end=m->graphics.gather_reject[9];
#if !GCNLLR_INDEPENDENT_SERVICES
    s->device_credits=m->scheduler.credits;s->device_services=m->scheduler.services;
#endif
    s->resource_arms=m->graphics.resource_arms;s->resource_traps=m->graphics.resource_traps;
    s->prepare_read=m->graphics.prepares[0];s->prepare_write=m->graphics.prepares[1];
    s->native_misses=m->native_misses;
    s->interpreted_instructions=m->fallback.instructions;
    s->fallback_ns=gcn_frame_ns(&m->frame_cost,m->fallback_ticks);
    s->gather_stores=m->gather_stores;s->gather_bytes=m->gather_bytes;
    s->scalar_device=m->scalar_device;s->scalar_flagged=m->scalar_flagged;
    s->scalar_cross=m->scalar_cross;s->scalar_reservation=m->scalar_reservation;
    s->scalar_journal=m->scalar_journal;
    s->prepare_cpu_read=m->prepare_cpu[0];s->prepare_cpu_write=m->prepare_cpu[1];
    s->prepare_fifo_read=m->graphics.fifo_prepares[0];s->prepare_fifo_write=m->graphics.fifo_prepares[1];
    s->prepare_gx_read=m->graphics.renderer_prepares;
    s->resource_compares=gx->resource_compares;s->resource_compare_bytes=gx->resource_compare_bytes;
    s->resource_skipped_bytes=gx->resource_skipped_bytes;s->resource_verified=gx->resource_verified;
    s->resource_refreshes=gx->resource_refreshes;
    s->prepare_resource_read=m->graphics.resource_prepares[0];
    s->prepare_resource_write=m->graphics.resource_prepares[1];
    s->gx_reinterpret_count=gx->reinterpret_count;s->gx_reinterpret_ns=gx->reinterpret_ns;
    s->render_cpu_ns=gx->render_cpu_ns;s->fifo_cpu_ns=gx->fifo_cpu_ns;
    s->compile_cpu_ns=gx->compile_cpu_ns;s->cache_writer_cpu_ns=gx->cache_writer_cpu_ns;
    s->session_writer_cpu_ns=gcn_session_writer_cpu_ns();
    s->blob_writer_cpu_ns=gx->blob_writer_cpu_ns;
    s->gx_palette_hits=gx->palette_hits;s->gx_palette_conversions=gx->palette_conversions;
    s->gx_palette_convert_ns=gx->palette_convert_ns;s->gx_palette_create_ns=gx->palette_create_ns;
    s->gx_palette_uncached=gx->palette_uncached;
    s->gx_palette_miss_no_identity=gx->palette_misses[0];s->gx_palette_miss_new_object=gx->palette_misses[1];
    s->gx_palette_miss_no_handle=gx->palette_misses[2];s->gx_palette_miss_texture_data=gx->palette_misses[3];
    s->gx_palette_miss_tlut_object=gx->palette_misses[4];s->gx_palette_miss_tlut_data=gx->palette_misses[5];
    s->gx_static_hits=gx->static_texture_hits;s->gx_static_creates=gx->static_texture_creates;
    s->gx_static_create_ns=gx->static_texture_create_ns;s->gx_static_uncached=gx->static_texture_uncached;
    s->gx_static_miss_no_identity=gx->static_texture_misses[0];s->gx_static_miss_new_object=gx->static_texture_misses[1];
    s->gx_static_miss_no_handle=gx->static_texture_misses[2];s->gx_static_miss_texture_data=gx->static_texture_misses[3];
    s->gx_static_miss_tlut_attached=gx->static_texture_misses[4];
    s->gx_dynamic_palette_conversions=gx->dynamic_palette_conversions;s->gx_texture_upload_bytes=gx->texture_upload_bytes;
    s->gx_eager_texture_copies=gx->eager_texture_copies;s->gx_owned_texture_copies=gx->owned_texture_copies;
    s->gx_copy_resolve_ns=gx->copy_resolve_ns;s->gx_copy_segment_ns=gx->copy_segment_ns;
    s->gx_copy_wait_ns=gx->copy_wait_ns;s->gx_copy_encode_ns=gx->copy_encode_ns;
    s->gx_copy_write_ns=gx->copy_write_ns;s->gx_owned_copy_capture_ns=gx->owned_copy_capture_ns;
    s->gx_resident_texture_hits=gx->resident_texture_hits;
    s->gx_resident_texture_materializations=gx->resident_texture_materializations;
    s->gx_resident_texture_incompatible=gx->resident_texture_incompatible;
#ifdef GCNLLR_GBA_LINK
    handheld_counters(m,s);
#endif
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
    s->gather_inline=m->function_cpu.gather.stores;
    s->gather_stores+=m->function_cpu.gather.stores;
    s->gather_bytes+=m->function_cpu.gather.appended;
    s->ppc_thread_saves=m->function_resume_events[GCN_RESUME_THREAD_SAVE];
    s->ppc_frame_waits=m->frame_wait_count;
    s->ppc_frame_wait_cycles=m->frame_wait_cycles;
    s->ppc_wait_interrupt=m->frame_wait[GCN_FRAME_WAIT_BAIL_INTERRUPT];
    s->ppc_wait_ee_off=m->frame_wait[GCN_FRAME_WAIT_BAIL_EE_OFF];
    s->ppc_wait_not_thread=m->frame_wait[GCN_FRAME_WAIT_BAIL_NOT_THREAD];
    s->ppc_wait_ready_queue=m->frame_wait[GCN_FRAME_WAIT_BAIL_READY_QUEUE];
    s->ppc_wait_loop_ee_off=m->frame_wait[GCN_FRAME_WAIT_LOOP_EE_OFF];
    s->ppc_wait_loop_ready_queue=m->frame_wait[GCN_FRAME_WAIT_LOOP_READY_QUEUE];
    s->ppc_wait_resume=m->frame_wait[GCN_FRAME_WAIT_DONE_RESUME];
    s->ppc_wait_slots=m->frame_wait[GCN_FRAME_WAIT_DONE_SLOTS];
    s->ppc_wait_guard=m->frame_wait[GCN_FRAME_WAIT_BAIL_GUARD];
    s->ppc_wait_higher=m->frame_wait[GCN_FRAME_WAIT_HIGHER];
    s->ppc_wait_foreign=m->frame_wait[GCN_FRAME_WAIT_FOREIGN];
    s->ppc_wait_park=m->frame_wait[GCN_FRAME_WAIT_PARK];
    s->ppc_wait_pin=m->frame_wait[GCN_FRAME_WAIT_PIN];
    s->ppc_wait_pending=m->frame_wait[GCN_FRAME_WAIT_PENDING];
    s->ppc_wait_solo=m->frame_wait[GCN_FRAME_WAIT_SOLO];
    s->ppc_wait_group=m->frame_wait[GCN_FRAME_WAIT_GROUP];
#define POLL_PREDICATE(i) s->ppc_wait_predicate##i=m->frame_wait[GCN_FRAME_WAIT_PREDICATE+i]
    POLL_PREDICATE(0);POLL_PREDICATE(1);POLL_PREDICATE(2);POLL_PREDICATE(3);
    POLL_PREDICATE(4);POLL_PREDICATE(5);POLL_PREDICATE(6);POLL_PREDICATE(7);
#undef POLL_PREDICATE
    s->ppc_wait_deadline=m->frame_wait[GCN_FRAME_WAIT_DONE_DEADLINE];
    s->ppc_work_cycles=m->function_cpu.work;
    s->ppc_services=m->function_services;s->ppc_generated_services=m->function_generated_services;
    s->ppc_skipped_cycles=m->function_idle.skipped;
    s->ppc_idle_spins=m->function_idle.spins;s->ppc_idle_cycles=m->function_idle.cycles;
    s->ppc_idle_ns=gcn_frame_ns(&m->frame_cost,m->function_idle.ticks);
#endif
    (void)gcn_hitch_span_totals(s->span_ns,s->spans,GCN_HITCH_CAUSE_COUNT);
}

/* retrace: also perform the boundary service first (a checkpoint load
 * presents immediately, with no separate retrace edge). */
static void present_field(GcnNativeMachine* m,u64 native_ns,bool retrace) {
    if (!m->graphics.renderer) return;
#if GCNLLR_INDEPENDENT_SERVICES
    /* Dependencies belong to actual scanout, not every VI beam step or SI
     * register access. Those frequent observations keep their own cursor. */
    if(!services_observe(m,GCN_DOMAIN_AUDIO|GCN_DOMAIN_GPU))return;
#endif
    if(retrace) {
        field_service(m);
        if(m->failed)return;
    }
    u32 address,width,height,stride;
    if (gcn_vi_xfb_info(&address,&width,&height,&stride) && field_scanout_visible(m)) {
#if defined(GCNLLR_RECOMP_NETPLAY) && !defined(GCNLLR_NETPLAY_FIELD_INPUT)
        if(gcn_netplay_active(&m->netplay)) {
            const GcnNetplayView view=gcn_vi_get_field_count()-m->netplay_view_field<=3u
                ? m->netplay_view:(GcnNetplayView){0,0,1,1,0};
            gcnllr_native_gx_scanout_view(view.x,view.y,view.columns,view.rows,
                m->netplay.aspect_width,m->netplay.aspect_height,view.trim_lines);
        }
#endif
#if defined(GCNLLR_NATIVE_RENDERER) && !defined(GCNLLR_SOFTWARE_GRAPHICS)
        gcnllr_native_gx_scanout_timing(native_ns);
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
        const bool recent=(u32)(gcn_vi_get_field_count()-m->camera_field)<=3u;
        gcnllr_native_gx_interpolation_views(m->camera_columns,m->camera_rows,recent?m->camera_count:0u);
#endif
#else
        (void)native_ns;
#endif
        /* present() services GX again first: a copy completed during
         * blanking, after the retrace service, belongs to this scanout. */
        if(!gcn_native_graphics_present(&m->graphics,address,width,height,stride))m->failed=true;
        else if(m->skip_bios) {
            m->skip_bios=false;
            fprintf(stderr,"[system-boot] first game scanout field=%llu\n",
                (unsigned long long)gcn_vi_get_field_count());
        }
    }
    m->graphics.renderer->status(&m->host_graphics);
    if (m->host_graphics.failed) m->failed=true;
    m->quit |= m->host_graphics.quit;
}

/* VI observes framebuffer ownership when active video starts. Retrace IRQs
 * and their handlers execute during blanking before this callback; a display
 * copy crossing the field boundary must not select an older XFB for a whole
 * extra field. Pacing, audio and input stay in field_present below. */
static void scanout_observed(GcnNativeMachine* m) {
    u32 address,width,height,stride;
    if(gcn_vi_xfb_info(&address,&width,&height,&stride))
        gcn_frame_display_scanout(&m->frame_cost,address,
            (height-1u)*stride+width*2u);
}

static void scanout_present(void* user) {
    GcnNativeMachine* m=user;
#ifdef GCNLLR_RECOMP_ROLLBACK
    // Replayed fields are guest scanouts too; only host presentation stops.
    if(m->replaying) {scanout_observed(m);return;}
#endif
    const GcnFramePhase previous=gcn_frame_phase(&m->frame_cost,GCN_FRAME_PRESENT);
    present_field(m,m->field_native_ns,false);
    // After present(): its service publishes copies completed in blanking.
    scanout_observed(m);
    gcn_frame_scanout(&m->frame_cost,gcn_vi_get_field_count(),m->video.last_cycles,
        m->graphics.presented_address,m->graphics.presented_generation,
        m->graphics.presented_token,m->host_graphics.display_copies);
    gcn_frame_phase(&m->frame_cost,previous);
}

static void begin_title_presentation(GcnNativeMachine* m) {
    /* A native re-entry after interpreter fallback is still the same title.
     * Advancing the boot boundary here can hide every game copy before VI
     * observes it, leaving pending display work without a scanout. */
    if(m->title_entered)return;
    m->title_entered=true;
    m->firmware_xfb_generation=m->graphics.xfb_generation;
#ifdef GCNLLR_NATIVE_AUDIO_HOST
    if(m->skip_bios)gcn_native_audio_host_suppress(false);
#endif
}

#ifdef GCNLLR_NATIVE_DEBUG
static bool service_paused_window(void* user) {
    GcnNativeMachine* m=user;
    if(m->graphics.renderer) {
        m->graphics.renderer->status(&m->host_graphics);
        m->failed|=m->host_graphics.failed;
        m->quit|=m->host_graphics.quit;
    }
    return !m->failed && !m->quit;
}
static bool service_peer_pause(void* user) {
    GcnNativeMachine* m=user;
    if(!gcn_native_audio_host_pause())m->failed=true;
    return service_paused_window(m);
}
static bool service_review_pause(GcnNativeMachine* m) {
    const u64 now=gcn_hitch_now_ns();
    if(now-m->last_pause_pulse<50000000u)return true;
    m->last_pause_pulse=now;
    if(!gcn_recompcore_link_paused(m->firmware))m->quit=true;
    return service_paused_window(m);
}
#endif

static void field_present(void* user,double seconds) {
    GcnNativeMachine* m=user;
    if(!m->failed && !m->quit && gcn_recompcore_linked(m->firmware)) {
        const GcnFramePhase before_link=gcn_frame_phase(&m->frame_cost,GCN_FRAME_NETPLAY);
        const bool ready=gcn_recompcore_link_field(m->firmware,gcn_vi_get_field_count());
        gcn_frame_phase(&m->frame_cost,before_link);
        if(!ready) {
            m->quit=true;
            return;
        }
    }
#ifdef GCNLLR_RECOMP_ROLLBACK
    if(m->replaying)return;
#endif
    gcn_hitch_context(gcn_vi_get_field_count(),m->host_graphics.presents);
    u32 edge_address,edge_width,edge_height,edge_stride;
    (void)gcn_vi_xfb_info(&edge_address,&edge_width,&edge_height,&edge_stride);
    gcn_frame_field_edge(&m->frame_cost,m->video.last_cycles,edge_address,m->graphics.xfb_generation);
    session_field(m,seconds); /* Gameplay Diagnostics: digest, view latch; before any admission */
    const GcnFramePhase previous=gcn_frame_phase(&m->frame_cost,GCN_FRAME_PRESENT);
#ifdef GCNLLR_NATIVE_AUDIO_HOST
    if(m->graphics.renderer && !m->failed && !m->quit && (!m->skip_bios || m->title_entered)) {
        gcn_frame_phase(&m->frame_cost,GCN_FRAME_PACING);
        gcn_native_wait_presentation(seconds);
        gcn_frame_phase(&m->frame_cost,GCN_FRAME_PRESENT);
    }
#endif
    u64 native_ns=0;
    if(seconds>0.0 && seconds<=1.0) {
        // The VI hook supplies the duration of the field that is starting.
        // Include fields that retain the previous XFB in the scanout clock.
        native_ns=m->scanout_native_ns+1;
        m->scanout_native_ns+=(u64)(seconds*1000000000.0+0.5);
    } else m->scanout_native_ns=0;
    m->field_native_ns=native_ns;
#if GCNLLR_INDEPENDENT_SERVICES
    /* Audio service and GPU retirement keep their original field barrier.
     * The later scanout observes them again at its own actual dependency. */
    if(m->graphics.renderer && !services_observe(m,GCN_DOMAIN_AUDIO|GCN_DOMAIN_GPU))return;
#endif
    /* Preserve the established input sampling boundary. Only framebuffer
     * observation moves past the register-defined vertical blanking region. */
    if(m->graphics.renderer) {
        const GcnFramePhase service_previous=gcn_frame_phase(&m->frame_cost,GCN_FRAME_FIELD_SERVICE);
        field_service(m);
        m->graphics.renderer->status(&m->host_graphics);
        m->failed|=m->host_graphics.failed;
        m->quit|=m->host_graphics.quit;
        if(!m->skip_bios || m->title_entered)apply_host_pads(m);
        gcn_frame_phase(&m->frame_cost,service_previous);
#ifdef GCNLLR_GBA_LINK
        if(m->handhelds && !m->failed && !m->quit)handheld_field(m);
#endif
    }
#ifdef GCNLLR_NATIVE_AUDIO_HOST
    if(!m->failed && !m->quit) {
        gcn_frame_phase(&m->frame_cost,GCN_FRAME_AUDIO_PRESENT);
        if(!gcn_native_audio_host_present())m->failed=true;
    }
#endif
    gcn_frame_phase(&m->frame_cost,previous);
    const GcnllrNativeGxStatus* gx=&m->host_graphics;
    GcnFrameWork work={.fifo_bytes=m->graphics.bytes,.draws=gx->draws,
        .display_copies=gx->display_copies,.texture_copies=gx->texture_copies,
        .resident_materializations=gx->resident_materializations,
        .gx_readback_ns=gx->readback_ns,.disc_io_ticks=m->peripherals.disc_io_ticks};
#ifdef GCNLLR_NATIVE_AUDIO_HOST
    work.audio_submit_ns=gcn_native_audio_host_submit_ns();
    work.stage.audio_cpu_ns=gcn_native_audio_worker_ns();
    const GcnNativeAudioHostStats sound=gcn_native_audio_host_stats();
    work.stage.audio_missing_bytes=sound.missing_bytes;
    work.stage.audio_producer_frames=sound.producer_frames;
#endif
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
    memcpy(work.native_resume,m->function_resume_events,sizeof(work.native_resume));
    work.sampled_resumes=m->function_resume_samples;
    work.resume_sample_ns=gcn_frame_ns(&m->frame_cost,m->function_resume_ticks);
#endif
    stage_counters(m,&work.stage);
    gcn_frame_publish(&m->frame_cost,gcn_vi_get_field_count(),m->graphics.xfb_generation,work);
    // Dropped frames are classified where copies complete and VI scans out
    // (gcn_frame_display_copy/_scanout), not from per-field copy counts.
    gcn_hitch_context(gcn_vi_get_field_count(),m->host_graphics.presents);
    GCN_DEV(dev_counters_publish(m,gcn_vi_get_field_count()));
}

#ifdef GCNLLR_NATIVE_DEBUG
#ifdef GCNLLR_RECOMP_ROLLBACK
static void rollback_debug(GcnNativeMachine*,GcnNativeDebugState*);
#endif
static void debug_replay_tick(void* user) {
    GcnNativeMachine* m=user;
    /* The development replay queue stages its tick-indexed inputs; the P
     * admission after this call (function_observe_entry) applies them. */
    m->session_in_tick=true;
    gcn_native_debug_replay_tick(m->debug);
    m->session_in_tick=false;
    session_title_tick(m);
}

static void debug_state(void* user,GcnNativeDebugState* s) {
    GcnNativeMachine* m=user;
    (void)services_observe(m,GCN_DOMAIN_ALL);
    s->dispatches=m->native_dispatches;s->cycles=m->clock.absolute_cycles;s->fields=gcn_vi_get_field_count();
#ifdef GCNLLR_GBA_LINK
    GbaHostStatus status;
    memset(&status,0,sizeof(status));
    status.size=sizeof(status);
    s->handheld_count=0;
    for(unsigned i=0;m->handhelds && i<4;++i) {
        if(!gba_host_status(m->handhelds,i,&status))continue;
        const unsigned j=s->handheld_count++;
        s->handheld[j].port=i;
        s->handheld[j].frames=status.frames;
        s->handheld[j].transfers=status.transfers;
        s->handheld[j].phase=status.phase;
        s->handheld[j].received=status.received;
        s->handheld[j].pc=status.pc;
        s->handheld[j].buttons=status.buttons;
        s->handheld[j].command=status.command;
        s->handheld[j].failures=status.failures;
    }
#endif
    s->misses=m->native_misses;s->cpu_interpreter_instructions=m->fallback.instructions;
    s->cpu_native_instructions=m->ppc_native_instructions;
    s->cpu_native_instructions_collected=GCNLLR_NATIVE_INSTRUCTION_STATE;
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
    s->cpu_native_instructions+=m->function_cpu.instructions;s->native_entries=m->function_entries_run;
#endif
    s->unsupported_instructions=m->unsupported_instructions;s->unsupported_io=m->unsupported_io;
    s->xfb_generation=m->graphics.xfb_generation;s->presents=m->host_graphics.presents;
    s->draws=m->host_graphics.draws;s->failed=m->failed;
#ifdef GCNLLR_RECOMP_ROLLBACK
    rollback_debug(m,s);
#endif
    s->disc_reads=m->peripherals.disc_reads;
    s->last_disc_offset=m->peripherals.last_disc_offset;s->last_disc_size=m->peripherals.last_disc_size;
    for (u32 port=0;port<GCN_SI_CHANNELS;port++)
        if (m->peripherals.si.ch[port].connected) s->connected_controllers|=1u<<port;
    s->overridden_controllers=m->controller_overrides;
    s->resident_copies=m->host_graphics.resident_copies;
    s->resident_materializations=m->host_graphics.resident_materializations;
    s->resident_scanouts=m->host_graphics.resident_scanouts;
    s->resident_textures=m->host_graphics.resident_textures;
    s->resident_texture_hits=m->host_graphics.resident_texture_hits;
    s->resident_texture_materializations=m->host_graphics.resident_texture_materializations;
    s->resident_texture_incompatible=m->host_graphics.resident_texture_incompatible;
    s->pi_cause=dol_interrupts_pi_cause(&m->interrupts);s->pi_mask=dol_interrupts_pi_mask(&m->interrupts);
    s->cp_status=gcn_cp_read(&m->graphics.cp,m->cpu,GCN_CP_BASE,2);
    s->cp_control=m->graphics.cp.reg[GCN_CP_CTRL/2];s->cp_distance=gcn_cp_fifo_rw_distance(&m->graphics.cp);
    s->pe_control=m->graphics.pe.reg[GCN_PE_CTRL/2];s->pe_finish=m->graphics.pe.signal_finish_interrupt;
    s->vi_di0=m->video.reg[GCN_VI_DI0/2];
    s->vi_halfline=m->video.half_line_count;memcpy(s->vi_registers,m->video.reg,sizeof(s->vi_registers));
    s->vi_interrupts=m->vi_interrupts;s->external_interrupts=m->external_interrupts;s->last_interrupt=m->last_interrupt;
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
    memcpy(s->native_resume,m->function_resume_events,sizeof(s->native_resume));
#endif
    s->pe_finish_signals=m->graphics.finish_signals;s->pe_finish_interrupts=m->pe_finish_interrupts;
    GcnNativeAudioStats a=gcn_native_audio_stats(m->native_audio);
    if(a.failed) {m->failed=true;s->failed=true;}
    s->dsp_provider=a.dsp.provider;s->dsp_failed=a.failed;s->dsp_pc=a.dsp.pc;
    s->dsp_updates=a.engine_updates;s->pcm_frames=a.pcm_frames;
    s->audio_cpu_cycles=a.cpu_cycles;s->dsp_cycle_budget=a.dsp_cycle_budget;
    s->dsp_native_instructions=a.dsp.native_instructions;s->dsp_interpreter_instructions=a.dsp.interpreter_instructions;
    s->dsp_misses=a.dsp.misses;s->dsp_bindings=a.dsp.bindings;
    s->dsp_mailbox_reads=a.mailbox_reads;s->dsp_mailbox_writes=a.mailbox_writes;s->aram_transfers=a.aram_transfers;
    s->dsp_control=a.control;s->dsp_mail_to_high=a.mail_to_high;s->dsp_mail_from_high=a.mail_from_high;
#ifdef GCNLLR_NATIVE_AUDIO_HOST
    s->audio=gcn_native_audio_host_stats();
#endif
}
static void debug_input(void* user,const GcnllrPad* pad,bool enabled) {
    GcnNativeMachine* m=user;
#ifdef GCNLLR_RECOMP_NETPLAY
    if(gcn_netplay_active(&m->netplay)) {
        m->netplay.local_override=enabled;
        m->netplay.local_pad=enabled ? *pad:gcn_netplay_neutral_pad();
        return;
    }
#endif
    if(!services_observe(m,GCN_DOMAIN_VIDEO))return;
    GcnSessionInput input=session_debug_input(m);
    if (enabled) {
        m->controller_overrides|=1u;
        session_set_port(&input,0,pad,true);
    } else {
        m->controller_overrides&=~1u;
        host_pads_into(m,&input);
    }
    (void)session_debug_admit(m,&input,"development pad input");
}
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
static bool debug_keyboard_mouse(void* user,u32 port,const GcnllrKeyboardMouseInput* input) {
    GcnNativeMachine* m=user;
#ifdef GCNLLR_RECOMP_NETPLAY
    if(gcn_netplay_active(&m->netplay))return false;
#endif
    if(port >= 4)return false;
    const u32 bit=1u<<port;
    if(input) {
        m->keyboard_mouse_inputs[port]=*input;
        m->keyboard_mouse_overrides|=bit;
    } else {
        m->keyboard_mouse_overrides&=~bit;
    }
    return true;
}
#endif

static bool debug_controller(void* user,u32 port,const GcnllrPad* pad,bool connected) {
    GcnNativeMachine* m=user;
#ifdef GCNLLR_RECOMP_NETPLAY
    if(gcn_netplay_active(&m->netplay)) {
        if(port!=m->netplay.ports[m->netplay.local_slot])return false;
        m->netplay.local_override=pad!=NULL;
        m->netplay.local_pad=pad && connected ? *pad:gcn_netplay_neutral_pad();
        return true;
    }
#endif
    if (port>=GCN_SI_CHANNELS || !services_observe(m,GCN_DOMAIN_VIDEO)) return false;
    GcnSessionInput input=session_debug_input(m);
    if (!pad) {
        m->controller_overrides&=~(1u<<port);
        if (port!=0) session_set_port(&input,port,NULL,false);
        host_pads_into(m,&input);
        (void)session_debug_admit(m,&input,"development controller release");
        return true;
    }
    m->controller_overrides|=1u<<port;
    session_set_port(&input,port,connected ? pad:NULL,false);
    return session_debug_admit(m,&input,"development controller override");
}
#ifdef GCNLLR_GAME_STATE
#include "machine_state.inc"
#ifdef GCNLLR_RECOMP_ROLLBACK
#include "machine_rollback.inc"
#endif
static bool machine_load_checkpoint(GcnNativeMachine* m,const GcnllrNativeGxCheckpointApi* renderer,
                                    const char* path,bool fresh) {
    session_intervention("checkpoint load");
    if(!gcn_machine_checkpoint_load_file(m,renderer,m->checkpoint_build,path,fresh))return false;
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
    m->restore_function_rels=fresh;
#endif
    m->controller_overrides=0;
    apply_host_pads(m);
#ifdef GCNLLR_NATIVE_AUDIO_HOST
    if(!gcn_native_audio_host_discontinuity(gcn_native_audio_output_rate(m->native_audio)))m->failed=true;
#endif
    /* The loaded machine starts a new presentation timeline. A load between a
     * retrace and active video must not give that field's scanout the timestamp
     * of the field that was running before the load. Rollback needs no reset:
     * re-simulation ends in the live field and skips its boundaries. */
    m->field_native_ns=0;
    if(!m->failed)present_field(m,0,true);
    if(!m->failed)fprintf(stderr,"[state] loaded at field %llu pc=%08X\n",
                         (unsigned long long)gcn_vi_get_field_count(),m->cpu->pc);
    return !m->failed;
}
static bool debug_state_file(void* user,const char* path,bool load) {
    GcnNativeMachine* m=user;
#ifdef GCNLLR_RECOMP_NETPLAY
    if(gcn_netplay_active(&m->netplay))return false;
#endif
    const GcnllrNativeGxCheckpointApi* renderer=gcnllr_native_gx_get_checkpoint_api(GCNLLR_NATIVE_GX_CHECKPOINT_ABI);
    if(!renderer)return false;
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
    /* A live native stack cannot be overwritten. Restart loads the file into
     * a fresh process and re-enters via the normal guest dispatch boundary. */
#ifdef GCNLLR_GCMB
    // A fresh host can restore a waiting receiver, never an active download.
    for (unsigned i=0;m->handhelds && i<4;++i) {
        GbaHostStatus status={0};
        status.size=sizeof(status);
        if (gba_host_status(m->handhelds,i,&status) && status.phase) return false;
    }
    if (m->peripherals.devices.ports) return false;
#endif
    if(load || m->ui_view_depth || m->copy_view_depth)return false;
#else
    if(load)return machine_load_checkpoint(m,renderer,path,false);
#endif
    GcnMachineCheckpoint* state=gcn_machine_checkpoint_capture(m,renderer);
    if(!state)return false;
    const bool saved=gcn_machine_checkpoint_save_file(state,m->checkpoint_build,path);
    gcn_machine_checkpoint_close(renderer,state);
    return saved;
}
#endif
static bool debug_write_ram(void* user,u32 offset,const u8* data,u32 size) {
#ifdef GCNLLR_RECOMP_NETPLAY
    if(gcn_netplay_active(&((GcnNativeMachine*)user)->netplay))return false;
#endif
    /* The write proceeds; a recording cannot place it at a guest position. */
    session_intervention("development guest RAM write");
    return host_write_ram(user,offset,data,size);
}
static bool debug_resize_window(void* user,u32 width,u32 height) {
    (void)user;
#if defined(GCNLLR_NATIVE_RENDERER) && !defined(GCNLLR_SOFTWARE_GRAPHICS)
    return gcnllr_native_gx_resize_window(width,height)!=0;
#else
    (void)width;(void)height;
    return false;
#endif
}
#if defined(GCNLLR_NATIVE_RENDERER) && !defined(GCNLLR_SOFTWARE_GRAPHICS)
static bool debug_request_present(void) {return gcnllr_native_gx_request_present()!=0;}
static bool debug_take_present(const u8** rgba,u32* width,u32* height) {
    return gcnllr_native_gx_take_present(rgba,width,height)!=0;
}
static bool debug_fullscreen(bool enabled) {return gcnllr_native_gx_fullscreen(enabled)!=0;}
#endif
static bool debug_disc(void* user,const char* path) {
    GcnNativeMachine* m=user;
#ifdef GCNLLR_RECOMP_NETPLAY
    if(gcn_netplay_active(&m->netplay))return false;
#endif
    if(!services_observe(m,GCN_DOMAIN_STORAGE))return false;
    session_intervention("development disc change");
    if (path && !gcn_native_peripherals_mount(&m->peripherals,path)) return false;
    if (!path) gcn_native_peripherals_close(&m->peripherals);
    if (!path && !m->title_entered) {
        m->skip_bios=false;
#ifdef GCNLLR_NATIVE_AUDIO_HOST
        gcn_native_audio_host_suppress(false);
#endif
    }
    peripheral_irqs(m);return true;
}
static bool debug_xfb(void* user,u32* a,u32* w,u32* h,u32* stride) {
    GcnNativeMachine* m=user;
    if (!m->graphics.renderer || !gcn_native_graphics_drain(&m->graphics)) return false;
    /* A debugger capture is an actual rendered-frame observation, including
     * any queued VI conversion/present. Do not count an unfinished frame as
     * completed work merely because its guest XFB generation is available. */
    if(m->graphics.renderer->capabilities&GCNLLR_NATIVE_GX_COMPLETED_SCANOUT) {
        u32 pixel;
        if(!m->graphics.renderer->peek(2,0,0,&pixel))return false;
    }
    return gcn_vi_xfb_info(a,w,h,stride)!=0;
}
#endif

static bool service_devices(GcnNativeMachine* m,u64 cycles) {
    if(!gcn_native_audio_advance(m->native_audio,cycles) || !audio_ok(m))return false;
    /* Preserve the functioning floor's device order: DSP/PCM before graphics
     * presentation can wait, then persistence and real VI/SI beam progress. */
    if(!gcn_native_graphics_advance(&m->graphics,cycles))m->failed=true;
    if(!gcn_native_peripherals_advance(&m->peripherals,m->cpu,m->clock.absolute_cycles) ||
       !gcn_recompcore_firmware_flush(m->firmware,m->clock.absolute_cycles,false))m->failed=true;
    gcn_native_peripherals_si_advance(&m->peripherals,m->clock.absolute_cycles);
    peripheral_irqs(m);
    gcn_vi_tick(m->clock.absolute_cycles);
    return !m->failed;
}

/* Immediate scheduling also advances devices below their next event.
 * Charge those small updates and TB/DEC bookkeeping to the calling phase.
 * The lagged scheduler has already filtered credits before this callback.
 * Neither mode skips a service or changes its cursor. */
static bool advance_devices(void* user,u64 cycles) {
    GcnNativeMachine* m=user;
    if(m->scheduler.mode==GCN_NATIVE_SCHEDULER_IMMEDIATE &&
       cycles<device_deadline(m,m->scheduler.cursor))
        return service_devices(m,cycles);
    const GcnFramePhase previous=gcn_frame_phase(&m->frame_cost,GCN_FRAME_DEVICE);
    const bool ok=service_devices(m,cycles);
    gcn_frame_phase(&m->frame_cost,previous);
    return ok;
}

#if GCNLLR_INDEPENDENT_SERVICES
static bool domain_advance(void* user,u32 domain,u64 elapsed,u64 now) {
    GcnNativeMachine* m=user;
    const GcnFramePhase previous=gcn_frame_phase(&m->frame_cost,GCN_FRAME_DEVICE);
    bool ok=false;
    switch(domain) {
    case GCN_DOMAIN_AUDIO:
        ok=gcn_native_audio_advance(m->native_audio,elapsed) && audio_ok(m);break;
    case GCN_DOMAIN_GPU:
        ok=gcn_native_graphics_advance(&m->graphics,elapsed);break;
    case GCN_DOMAIN_STORAGE:
        ok=gcn_native_peripherals_advance(&m->peripherals,m->cpu,now) &&
           gcn_recompcore_firmware_flush(m->firmware,now,false);
        peripheral_irqs(m);break;
    case GCN_DOMAIN_VIDEO:
        /* SI registers live in this domain: transfer points first, at their
         * own wire-time cycles, then the beam (polls, field callbacks). Field
         * presentation brings its own audio and GX dependencies. */
        gcn_native_peripherals_si_advance(&m->peripherals,now);peripheral_irqs(m);
        gcn_vi_tick(now);ok=!m->failed;break;
    }
    gcn_frame_phase(&m->frame_cost,previous);
    return ok;
}
static u64 domain_deadline(void* user,u32 domain,u64 cursor) {
    GcnNativeMachine* m=user;
    switch(domain) {
    case GCN_DOMAIN_AUDIO:return gcn_native_audio_deadline(m->native_audio);
    case GCN_DOMAIN_GPU:
#if GCNLLR_GX_ONE_COPY
        if(!gcn_native_graphics_service_needed(&m->graphics))return UINT64_MAX;
#endif
        /* The effect pump must also make progress when the guest submits no
         * new FIFO bytes (pending maps/PE completion). Never gate it solely
         * on batch_size as in the older combined scheduler. */
        return m->graphics.renderer ? (m->graphics.elapsed<12288u?12288u-m->graphics.elapsed:1u):UINT64_MAX;
    case GCN_DOMAIN_STORAGE: {
        const u64 firmware=gcn_recompcore_firmware_deadline(m->firmware,cursor);
        const u64 disc=gcn_native_peripherals_deadline(&m->peripherals,cursor);
        return disc<firmware ? disc:firmware;
    }
    case GCN_DOMAIN_VIDEO: {
        const u64 beam=gcn_vi_deadline_distance(&m->video,cursor);
        const u64 serial=gcn_native_peripherals_si_deadline(&m->peripherals,cursor);
        return serial<beam ? serial:beam;
    }
    default:return 1;
    }
}
static u32 io_domains(u32 address) {
    if(address>=0x0C000000u && address<0x0D000000u)address|=0xC0000000u;
    if((address>=0xCC005000u && address<0xCC005080u) ||
       (address>=0xCC006C00u && address<0xCC006C40u))return GCN_DOMAIN_AUDIO;
    if((address>=0xCC002000u && address<0xCC002100u) ||
       (address>=0xCC006400u && address<0xCC006500u))return GCN_DOMAIN_VIDEO;
    if((address>=0xCC006000u && address<0xCC006100u) ||
       (address>=0xCC006800u && address<0xCC006900u))return GCN_DOMAIN_STORAGE;
    if((address>=0xC8000000u && address<0xCC002000u) ||
       (address>=0xCC008000u && address<0xCC008020u))return GCN_DOMAIN_GPU;
    /* PI causes aggregate sources; unknown/shared MMIO stays conservative. */
    return GCN_DOMAIN_ALL;
}
#endif
static bool services_observe(GcnNativeMachine* m,u32 mask) {
#if GCNLLR_INDEPENDENT_SERVICES
    if(!m->failed && gcn_domains_observe(&m->domains,mask,m->clock.absolute_cycles))return true;
    m->failed=true;m->cpu->exception|=PPC_EXC_PROGRAM;return false;
#else
    (void)mask;return scheduler_barrier(m);
#endif
}
static bool services_observe_io(GcnNativeMachine* m,u32 address) {
#if GCNLLR_INDEPENDENT_SERVICES
    return services_observe(m,io_domains(address));
#else
    (void)address;return scheduler_barrier(m);
#endif
}
static void services_changed(GcnNativeMachine* m,u32 address) {
#if GCNLLR_INDEPENDENT_SERVICES
    gcn_domains_changed(&m->domains,io_domains(address));
#else
    (void)m;(void)address;
#endif
}
static void advance(CPUState* cpu, u64 cycles, void* user) {
    GcnNativeMachine* m=user;
    /* cycle_domain already removed the unexecuted suffix from this credit.
     * TB/DEC are immediate in both modes; device cursor uses absolute cycles. */
    gcn_native_clock_advance(&m->clock_registers,cpu,cycles);
    if(!
#if GCNLLR_INDEPENDENT_SERVICES
        gcn_domains_credit(&m->domains,m->clock.absolute_cycles)
#else
        gcn_native_scheduler_credit(&m->scheduler,m->clock.absolute_cycles)
#endif
    ) {
        m->failed=true;cpu->exception|=PPC_EXC_PROGRAM;
    }
}

static void observe(CPUState* cpu) {
    GcnNativeMachine* m = cpu->external_user_data;
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
    if(m->function_running)return;
#endif
    bluewake_cycle_domain_observe(&m->clock, cpu, cpu->cycle_observation_suffix);
}

static void* external_pointer(CPUState* cpu, u32 address, u32 size) {
    GcnNativeMachine* m = cpu->external_user_data;
    /* Real exception entry disables translation. Its low physical loads and
     * stores still name MEM1, without enabling a global alias that would also
     * make invalid translated null pointers silently succeed. */
    if (!(cpu->msr&PPC_MSR_DR) && size<=cpu->ram_size && address<=cpu->ram_size-size)
        return cpu->ram+address;
    u32 offset = address - 0xE0000000u;
    if (size <= sizeof(m->locked_cache) && offset <= sizeof(m->locked_cache) - size)
        return m->locked_cache + offset;
    return NULL;
}

static u32 canonical_io(u32 address) {
    return address >= 0x0C000000u && address < 0x0D000000u ? address | 0xC0000000u : address;
}

static void io_failure(CPUState* cpu, const char* operation, u32 address, u8 size) {
    GcnNativeMachine* m = cpu->external_user_data;
    fprintf(stderr, "[system-native] unsupported-%s pc=%08X address=%08X size=%u\n",
            operation, cpu->pc, address, size);
    if (!m->unsupported_io) {
        fprintf(stderr,"[system-memory-fault] field=%llu msr=%08X lr=%08X r1=%08X r3=%08X\n",
                (unsigned long long)gcn_vi_get_field_count(),cpu->msr,cpu->lr,cpu->gpr[1],cpu->gpr[3]);
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
        if (m->function_running) {
            const DrNativeCpu* native=&m->function_cpu;
            /* Lean bodies publish at call/service boundaries, so this bank is
             * context for the fault, not a per-instruction register snapshot. */
            fprintf(stderr,"[system-memory-fault] native-boundary pc=%08X lr=%08X r1=%08X r3=%08X nonvolatile=",
                    native->instruction_pc,native->lr,native->gpr[1],native->gpr[3]);
            for(unsigned i=0;i<18;++i)fprintf(stderr,"%s%08X",i ? ",":"",native->nonvolatile_gpr[i]);
            fputc('\n',stderr);
        }
#endif
#if GCNLLR_DEVELOPMENT
        const u32 count=m->dev_entry_cursor<GCN_DEV_ENTRY_HISTORY ? m->dev_entry_cursor:GCN_DEV_ENTRY_HISTORY;
        fprintf(stderr,"[system-memory-fault] recent-native-entries=");
        for(u32 i=0;i<count;++i)
            fprintf(stderr,"%s%08X",i ? ",":"",m->dev_entries[(m->dev_entry_cursor-count+i)%GCN_DEV_ENTRY_HISTORY]);
        fputc('\n',stderr);
#endif
    }
    m->unsupported_io++;
    m->failed = true;
    cpu->exception |= PPC_EXC_PROGRAM;
}

/* Data aliases outside the fixed console windows. The SDK can install a
 * hashed page table and change mappings live. Walk it on demand so tlbie
 * never leaves a cached host pointer behind. No implicit low-RAM mirror. */
static bool data_page(GcnNativeMachine* m,u32 ea,bool store,u32* physical) {
    CPUState* cpu=m->cpu;
    const u32 sdr=m->spr[25],sr=cpu->sr[ea>>28];
    if(!(cpu->msr&PPC_MSR_DR) || !sdr || (sr&0x80000000u))return false;
    const u32 vsid=sr&0xffffffu;
    const u32 hash=(vsid^((ea>>12)&0xffffu))&0x7ffffu;
    const u32 mask=((sdr&511u)<<16)|0xffffu;
    if((sdr&0xffff0000u)&mask)return false;
    for(u32 h=0;h<2;++h) {
        const u32 group=(sdr&0xffff0000u)|(((h?~hash:hash)<<6)&mask);
        if(group>=cpu->ram_size || cpu->ram_size-group<64 ||
           !memory_prepare(m,group,64,false))return false;
        const u32 tag=0x80000000u|(vsid<<7)|(h<<6)|((ea>>22)&63u);
        for(u32 i=group;i<group+64;i+=8) {
            if(read_be32(cpu->ram+i)!=tag)continue;
            const u32 pte=read_be32(cpu->ram+i+4),pp=pte&3u;
            const bool key=(sr&((cpu->msr&PPC_MSR_PR)?0x20000000u:0x40000000u))!=0;
            if((key && !pp) || (store && (pp==3 || (key && pp!=2))))return false;
            const u32 page=pte&0xfffff000u;
            if(page>=cpu->ram_size || cpu->ram_size-page<4096)return false;
            const u32 updated=pte|0x100u|(store?0x80u:0);
            if(updated!=pte) {
                if(!memory_prepare(m,i+4,4,true) || !dma_memory_written(m,i+4,4))return false;
                write_be32(cpu->ram+i+4,updated);
            }
            *physical=page|(ea&4095u);
            return true;
        }
    }
    return false;
}

static bool paged_scalar(GcnNativeMachine* m,u32 ea,u8 size,bool store,u64* value) {
    if(!size || size>8 || ea>UINT32_MAX-(size-1u))return false;
    u32 offsets[2];
    const u32 left=4096u-(ea&4095u),first=size<left?size:left;
    if(!data_page(m,ea,store,offsets) ||
       (size>first && !data_page(m,ea+first,store,offsets+1)))return false;
    if(!store)*value=0;
    for(u32 i=0;i<size;) {
        const u32 offset=offsets[i!=0],count=i?size-first:first;
        if(!memory_prepare(m,offset,count,store) ||
           (store && !dma_memory_written(m,offset,count)))return false;
        u8* bytes=m->cpu->ram+offset;
        for(u32 j=0;j<count;++j,++i) {
            if(store)bytes[j]=(u8)(*value>>((size-1-i)*8));
            else *value=(*value<<8)|bytes[j];
        }
    }
    return true;
}

static u64 read_register(CPUState* cpu,u32 address,u8 size) {
    GcnNativeMachine* m=cpu->external_user_data;
    u64 value;
    if (gcn_recompcore_firmware_read(m->firmware, address, size, &value)) return value;
    address = canonical_io(address);
    if (gcn_native_graphics_read(&m->graphics,address,size,&value)) {
        if (m->graphics.failed) m->failed=true;
        return value;
    }
    if (address >= GCN_VI_BASE && (u64)address + size <= GCN_VI_BASE + GCN_VI_SIZE)
        return gcn_vi_read(&m->video,cpu,address,size);
    if(gcn_native_audio_read(m->native_audio,address,size,&value))
        return audio_ok(m) ? value:0;
    if (address >= GCN_MI_BASE && (u64)address + size <= GCN_MI_BASE + GCN_MI_SIZE)
        return gcn_mi_read(&m->mi, cpu, address, size);
    if (address >= DOL_PI_BASE && address < DOL_PI_BASE + 0x40u && size == 4 && !(address & 3)) {
        /* The real VI device above owns this source. The donor's combined
         * MMIO reader also syncs its unused VI register bank and would clear
         * the source immediately before the guest interrupt handler sees it. */
        if (address == DOL_PI_BASE) return dol_interrupts_pi_cause(&m->interrupts);
        if (address == DOL_PI_BASE+4) return dol_interrupts_pi_mask(&m->interrupts);
        return m->pi[(address - DOL_PI_BASE) / 4];
    }
    if (gcn_native_peripherals_read(&m->peripherals,address,size,&value)) {
        peripheral_irqs(m);return value;
    }
    if(paged_scalar(m,address,size,false,&value))return value;
    io_failure(cpu, "read", address, size);
    return 0;
}

static u64 read_io(CPUState* cpu, u32 address, u8 size) {
    GcnNativeMachine* m = cpu->external_user_data;
    if (m->failed) return 0;
    u64 value;
    const u8* pointer = external_pointer(cpu, address, size);
    if (pointer) {
        if(!gcn_native_memory_prepare_pointer(cpu->ram,cpu->ram_size,pointer,size,false))return 0;
        value = 0;
        for (u8 i = 0; i < size; i++) value = (value << 8) | pointer[i];
        return value;
    }
    if(mmio_profile_enabled)mmio_profile_record(address,cpu->pc,false);
    observe(cpu);
#if GCNLLR_NATIVE_VIDEO_READS
    if(io_domains(address)==GCN_DOMAIN_VIDEO) {
        if(!gcn_native_video_read_ready(&m->domains,&m->video,m->clock.absolute_cycles)) {
            m->failed=true;cpu->exception|=PPC_EXC_PROGRAM;return 0;
        }
        value=read_register(cpu,address,size);
        /* SI input reads may clear an IRQ, but do not move its poll deadline.
         * A pre-read one-cycle IRQ budget is conservative until the next edge.
         * No read here can create a newly earlier interrupt/deadline. */
        return m->failed?0:value;
    }
#endif
    if(!services_observe_io(m,address))return 0;
    value=read_register(cpu,address,size);
    services_changed(m,address);
    bluewake_cycle_domain_rebudget(&m->clock,cpu);
    return m->failed?0:value;
}

static void write_register(CPUState* cpu,u32 address,u64 value,u8 size) {
    GcnNativeMachine* m=cpu->external_user_data;
    if (gcn_recompcore_firmware_write(m->firmware, address, size, value, m->clock.absolute_cycles)) return;
    address = canonical_io(address);
    if (gcn_native_graphics_write(&m->graphics,address,size,value)) {
        if (m->graphics.failed) m->failed=true;
        return;
    }
    if (address >= GCN_VI_BASE && (u64)address + size <= GCN_VI_BASE + GCN_VI_SIZE) {
        gcn_vi_write(&m->video,cpu,address,(u32)value,size); return;
    }
    if(gcn_native_audio_write(m->native_audio,address,size,value)) {(void)audio_ok(m);return;}
    if (address >= GCN_MI_BASE && (u64)address + size <= GCN_MI_BASE + GCN_MI_SIZE) {
        gcn_mi_write(&m->mi, cpu, address, (u32)value, size);
        return;
    }
    if (address >= DOL_PI_BASE && address < DOL_PI_BASE + 0x40u && size == 4 && !(address & 3)) {
        if (address == DOL_PI_BASE || address == DOL_PI_BASE + 4) {
            dol_interrupts_mmio_write(&m->interrupts, address, size, value);
            if(address==DOL_PI_BASE && (value&(DOL_PI_CAUSE_VI|DOL_PI_CAUSE_SI|DOL_PI_CAUSE_DI)))
                gcn_vi_acknowledge_sources(&m->video);
        } else if (address != DOL_PI_BASE + 0x2Cu) {
            m->pi[(address - DOL_PI_BASE) / 4] = (u32)value;
        }
        if(address==DOL_PI_BASE+0x24u && !(value&4u))gcn_native_peripherals_reset_drive(&m->peripherals,true);
        return;
    }
    if (gcn_native_peripherals_write(&m->peripherals,cpu,address,size,value)) {
        peripheral_irqs(m);
        return;
    }
    if(paged_scalar(m,address,size,true,&value))return;
    io_failure(cpu, "write", address, size);
}

static void write_io(CPUState* cpu, u32 address, u64 value, u8 size) {
    GcnNativeMachine* m = cpu->external_user_data;
    if (m->failed) return;
    u8* pointer=external_pointer(cpu,address,size);
    if (pointer) {
        if(!gcn_native_memory_prepare_pointer(cpu->ram,cpu->ram_size,pointer,size,true))return;
        const bool mem1=address<cpu->ram_size;
        if (mem1 && g_mem_write_journal) g_mem_write_journal(address,size,g_mem_write_journal_user);
        for (u8 i=0;i<size;i++) pointer[size-1u-i]=(u8)(value>>(i*8u));
        if (mem1) {
            dol_guest_memory_dirty_mark(address,size);
            if (cpu->reserve_valid && !(((cpu->reserve_addr&0x1FFFFFFFu)^address)&~31u)) cpu->reserve_valid=false;
        }
        return;
    }
    /* Same donor gather fast path: FIFO bytes need no unrelated clock or
     * device observation per store. Ordered observations drain the batch. */
    const u32 io=canonical_io(address);
    if(mmio_profile_enabled)mmio_profile_record(io,cpu->pc,true);
    if (io>=0xCC008000u && io<0xCC008020u) {
        gcn_native_graphics_write(&m->graphics,io,size,value);
        services_changed(m,io);
        if (m->graphics.failed) m->failed=true;
        return;
    }
    observe(cpu);
    if(!services_observe_io(m,address))return;
    write_register(cpu,address,value,size);
    services_changed(m,address);
    bluewake_cycle_domain_rebudget(&m->clock,cpu);
}

static u32 spr_read(CPUState* cpu, u16 spr, u32 cia) {
    (void)cia;
    GcnNativeMachine* m = cpu->external_user_data;
    if (spr == 268 || spr == 269) {
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
        if(m->function_running)return spr==268 ? (u32)cpu->timebase : (u32)(cpu->timebase>>32);
#endif
        u64 timebase;
        if (!gcn_native_clock_peek_timebase(&m->clock_registers,cpu,&timebase)) {
            observe(cpu);
            timebase=cpu->timebase;
        }
        return spr == 268 ? (u32)timebase:(u32)(timebase >> 32);
    }
    observe(cpu);
    if (spr == 22) return m->clock_registers.decrementer;
    return m->spr[spr & 1023u];
}

static void locked_cache_dma(GcnNativeMachine* m, u32 lower) {
    CPUState* cpu = m->cpu;
    const u32 upper = m->spr[922];
    const u32 lines = ((upper & 31u) << 2) | ((lower >> 2) & 3u);
    const u32 size = (lines ? lines : 128u) * 32u;
    const u32 offset = upper & 0x1FFFFFE0u;
    const bool load = (lower & 16u) != 0;
    if (offset > cpu->ram_size || size > cpu->ram_size - offset) {
        io_failure(cpu, "locked-cache DMA", offset, 32);
        return;
    }
    if (!memory_prepare(m, offset, size, !load)) return;
    if (!load && (!gcn_native_module_prepare_write(m->module, offset, size) ||
                  !dma_memory_written(m, offset, size))) {
        m->failed = true;
        cpu->exception |= PPC_EXC_PROGRAM;
        return;
    }

    /* The locked-cache address wraps independently of the linear RAM range.
     * Complete the command synchronously, as the reference provider does. */
    const u32 cache_size = sizeof(m->locked_cache);
    const u32 cache_offset = lower & ((cache_size - 1u) & ~31u);
    const u32 remaining = cache_size - cache_offset;
    const u32 first = size < remaining ? size : remaining;
    if (load) {
        memcpy(m->locked_cache + cache_offset, cpu->ram + offset, first);
        if (size > first) memcpy(m->locked_cache, cpu->ram + offset + first, size - first);
    } else {
        memcpy(cpu->ram + offset, m->locked_cache + cache_offset, first);
        if (size > first) memcpy(cpu->ram + offset + first, m->locked_cache, size - first);
    }
}

static void spr_write(CPUState* cpu, u16 spr, u32 value, u32 cia) {
    (void)cia;
    GcnNativeMachine* m = cpu->external_user_data;
    if (spr == 22) {
        observe(cpu);gcn_native_clock_write_decrementer(&m->clock_registers,value);
        bluewake_cycle_domain_rebudget(&m->clock,cpu);return;
    }
    if (spr == 284 || spr == 285) {
        bluewake_cycle_domain_write_timebase(&m->clock, cpu, spr, value);
        return;
    }
    if (spr == 921) {
        /* Programming WPAR resets the uncommitted gather buffer, even
         * when the address is unchanged. GX redirects the PI destination
         * after this write. Carrying GXFlush's trailing NOPs across that
         * boundary shifts the first burst written to the new destination. */
        m->graphics.gather_size = 0;
        m->graphics.direct_gather = false;
        m->spr[921] = value & ~31u;
        return;
    }
    if (spr == 923) {
        m->spr[923] = value & ~2u;
        if (value & 2u) {
            observe(cpu);
            if (!m->failed) locked_cache_dma(m, value);
        }
        return;
    }
    m->spr[spr & 1023u] = value;
}

static void unsupported_instruction(CPUState* cpu, u32 raw, u32 cia) {
    GcnNativeMachine* m = cpu->external_user_data;
    if(m->ppc_native_instructions)--m->ppc_native_instructions;
    fprintf(stderr, "[system-native] unsupported-instruction pc=%08X raw=%08X\n", cia, raw);
    m->unsupported_instructions++;
#if GCNLLR_QA_STOP_ON_MISS
    m->failed=true;
#else
    const s64 downcount=cpu->downcount;
    const u64 fallback_start=gcn_frame_now();
    if(!gcn_native_fallback_instruction(cpu,&m->fallback,raw,cia))m->failed=true;
    m->fallback_ticks+=gcn_frame_now()-fallback_start;
    /* The generated instruction body owns its cycle charge. */
    cpu->downcount=downcount;
#endif
}

static void exi_irq(void* user, bool asserted) {
    GcnNativeMachine* m = user;
    dol_interrupts_set_source(&m->interrupts, DOL_PI_CAUSE_EXI, asserted);
}

static void video_irq(void* user, int asserted) {
    GcnNativeMachine* m = user;
    if(asserted && !m->vi_asserted) {
        m->vi_interrupts++;
        gcn_frame_mark(&m->frame_cost,GCN_FIELD_VI_IRQ,m->video.last_cycles,DOL_PI_CAUSE_VI);
    }
    m->vi_asserted=asserted!=0;
    dol_interrupts_set_source(&m->interrupts,DOL_PI_CAUSE_VI,asserted != 0);
}
static void cp_irq(void* user,int asserted) {
    GcnNativeMachine* m=user;
    dol_interrupts_set_source(&m->interrupts,DOL_PI_CAUSE_CP,asserted!=0);
}
static void pe_irq(void* user,u32 cause,int asserted) {
    GcnNativeMachine* m=user;
    dol_interrupts_set_source(&m->interrupts,cause,asserted!=0);
}

static void audio_irq(void* user,u32 cause,bool asserted) {
    GcnNativeMachine* m = user;
    if(cause!=DOL_PI_CAUSE_AI && cause!=DOL_PI_CAUSE_DSP) {m->failed=true;return;}
    bool* level=cause==DOL_PI_CAUSE_AI?&m->ai_asserted:&m->dsp_asserted;
    if(asserted && !*level)
        gcn_frame_mark(&m->frame_cost,cause==DOL_PI_CAUSE_AI?GCN_FIELD_AI_IRQ:GCN_FIELD_DSP_IRQ,
            gcn_native_audio_cycles(m->native_audio),cause);
    *level=asserted;
    dol_interrupts_set_source(&m->interrupts,cause,asserted);
}
static u64 audio_timebase(void* user) {return ((GcnNativeMachine*)user)->cpu->timebase;}
#if GCNLLR_DSP_NEEDS_ROMS
static bool read_bios_blob(const char* ipl,const char* name,u8* bytes,size_t size) {
    const char* slash=strrchr(ipl,'/');const char* backslash=strrchr(ipl,'\\');
    if(!slash || (backslash && backslash>slash))slash=backslash;
    const size_t prefix=slash ? (size_t)(slash-ipl)+1u:0u;
    char* path=malloc(prefix+strlen(name)+1u);if(!path)return false;
    memcpy(path,ipl,prefix);strcpy(path+prefix,name);
    FILE* file=fopen(path,"rb");free(path);if(!file)return false;
    const bool ok=fread(bytes,1,size,file)==size && fgetc(file)==EOF;
    const int closed=fclose(file);return ok && !closed;
}
#endif
static bool audio_start(GcnNativeMachine* m,const char* ipl) {
    GcnNativeAudioConfig c={0};
    c.engine.mem1=m->cpu->ram;c.engine.mem1_size=m->cpu->ram_size;
    if(c.engine.mem1_size>0x01800000u)c.engine.mem1_size=0x01800000u;
    aram_init();m->aram_live=aram_buffer()!=NULL;if(!m->aram_live)return false;
    c.engine.aram=aram_buffer();c.engine.aram_size=ARAM_SIZE;
#if GCNLLR_DSP_NEEDS_ROMS
    if(!read_bios_blob(ipl,"dsp_rom.bin",m->dsp_rom,sizeof(m->dsp_rom)) ||
       !read_bios_blob(ipl,"dsp_coef.bin",m->dsp_coef,sizeof(m->dsp_coef)) ||
       memcmp(m->dsp_rom,gcn_dsp_expected_rom,sizeof(m->dsp_rom)) ||
       memcmp(m->dsp_coef,gcn_dsp_expected_coef,sizeof(m->dsp_coef))) {
        fprintf(stderr,"[system-native] DSP ROM/coefficient differs from compiled input identity\n");return false;
    }
    c.engine.irom=m->dsp_rom;c.engine.irom_size=sizeof(m->dsp_rom);
    c.engine.coef=m->dsp_coef;c.engine.coef_size=sizeof(m->dsp_coef);
#else
    (void)ipl;
#endif
    c.engine.user=m;c.engine.prepare=memory_prepare;c.engine.written=dma_memory_written;
    c.engine.timebase=audio_timebase;c.irq=audio_irq;
    c.disc=&m->peripherals;c.stream=gcn_disc_audio;
    m->native_audio=gcn_native_audio_create(&c);return m->native_audio && audio_ok(m);
}

#ifdef GCNLLR_FUNCTION_NATIVE_CPU
#include "function_cpu.inc"
#endif

/* Bounded exit records go to the launcher's session directory
 * (GCNLLR_SESSION_DIRECTORY; the working directory only when unset). Each is
 * written under a pending name and renamed, so no reader sees a partial file. */
typedef int (*SessionRecordWriter)(FILE*,const GcnNativeMachine*);
static int write_hitch_record(FILE* file,const GcnNativeMachine* m) {
    (void)m;return gcn_hitch_dump(file);
}
static int write_frame_cost_record(FILE* file,const GcnNativeMachine* m) {
    gcn_frame_cost_dump(file,&m->frame_cost);return !ferror(file);
}
static void write_session_record(const GcnNativeMachine* m,const char* name,SessionRecordWriter writer) {
    const char* directory=getenv("GCNLLR_SESSION_DIRECTORY");
    char path[4096],pending[4096+16];
    const int length=directory && *directory ? snprintf(path,sizeof(path),"%s/%s",directory,name)
                                              : snprintf(path,sizeof(path),"%s",name);
    if(length<0 || (size_t)length>=sizeof(path)) {
        fprintf(stderr,"[system-records] %s: session path is too long\n",name);return;
    }
    snprintf(pending,sizeof(pending),"%s.pending",path);
    FILE* file=fopen(pending,"wb");
    if(!file) {fprintf(stderr,"[system-records] cannot create %s\n",pending);return;}
    const int written=writer(file,m);
    if(fclose(file)!=0 || !written) {
        remove(pending);fprintf(stderr,"[system-records] cannot write %s\n",path);return;
    }
#ifdef _WIN32
    const bool replaced=MoveFileExA(pending,path,MOVEFILE_REPLACE_EXISTING)!=0;
#else
    const bool replaced=rename(pending,path)==0;
#endif
    if(!replaced) {remove(pending);fprintf(stderr,"[system-records] cannot publish %s\n",path);}
}
#ifdef GCNLLR_GBA_LINK
static int write_link_record(FILE* file,const GcnNativeMachine* m) {
    return gcn_link_dump(file,&m->link_events);
}
#endif
static void write_session_records(const GcnNativeMachine* m) {
    write_session_record(m,"hitches.json",write_hitch_record);
    write_session_record(m,"frame-costs.json",write_frame_cost_record);
#ifdef GCNLLR_GBA_LINK
    if(m->link_events.ports)write_session_record(m,"link-events.json",write_link_record);
#endif
}

int main(int argc, char** argv) {
    /* The launcher timestamps diagnostic lines as they arrive over a pipe. */
    setvbuf(stderr,NULL,_IONBF,0);
    mmio_profile_init();
    const char* capture = getenv("GCNLLR_NATIVE_CAPTURE");
    /* Raw compiler-input dumps belong to the deliberately stopping QA
     * product. Recoverable player misses retain counters and a short summary,
     * never a full memory-region dump for every interpreted instruction. */
    const bool capture_misses = GCNLLR_QA_STOP_ON_MISS && (!capture || strcmp(capture,"0"));
    bool boot=false,play=false,menu=false,hidden=false,muted=false,unpaced=false,start_paused=false;
    bool hold_for_query=false;
    const char* show_bios_env=getenv("GCNLLR_SHOW_BIOS");
    bool show_bios=show_bios_env && !strcmp(show_bios_env,"1");
    u16 debug_port=0;
    u32 replay_pad_read=0;
    u64 dispatch_limit=0,guest_seconds=0;
    const char* data=NULL;const char* cache=NULL;const char* disc=NULL;const char* module_path=NULL;
    const char* card_paths[2]={NULL,NULL};
    const char* sram_path=NULL;
#ifdef GCNLLR_GAME_STATE
    const char* checkpoint_id=NULL;
    const char* start_state=NULL;
    const char* state_card=NULL;
#endif
#ifdef GCNLLR_RECOMP_NETPLAY
    const char* netplay_args[7]={0};
    const char* netplay_pipe[2]={0};
    bool netplay_blank_card=false;
#endif
#ifdef GCNLLR_RECOMP_ROLLBACK
    u32 rollback_pad_entry=0;
#endif
    GcnSessionArgs session={0};
    if (argc<2) return 2;
    for (int i=GCNLLR_HLE_BOOT ? 1:2;i<argc;i++) {
        if (!strcmp(argv[i],"--boot")) boot=true;
        else if (!strcmp(argv[i],"--play")) play=boot=true;
        else if (!strcmp(argv[i],"--menu")) menu=boot=true;
        else if (!strcmp(argv[i],"--show-bios")) show_bios=true;
        else if (!strcmp(argv[i],"--hidden")) hidden=true;
        else if (!strcmp(argv[i],"--mute")) muted=true;
        else if (!strcmp(argv[i],"--unpaced")) unpaced=true;
        else if (!strcmp(argv[i],"--start-paused")) start_paused=true;
        else if (!strcmp(argv[i],"--hold-for-query")) hold_for_query=true;
        else if ((!strcmp(argv[i],"--dispatch-limit") || !strcmp(argv[i],"--guest-seconds")) && i+1<argc) {
            const bool seconds=!strcmp(argv[i],"--guest-seconds");
            char* end;const char* text=argv[++i];unsigned long long value=strtoull(text,&end,10);
            if(!*text || *end || !value || value>(seconds ? 3600ull:1000000000000ull))return 2;
            if(seconds)guest_seconds=value;else dispatch_limit=value;
        }
        else if (!strcmp(argv[i],"--debug-port") && i+1<argc) {
            char* end;const char* text=argv[++i];unsigned long value=strtoul(text,&end,10);
            if (!*text || *end || !value || value>65535) return 2;
            debug_port=(u16)value;
        }
        else if (!strcmp(argv[i],"--replay-pad-read") && i+1<argc) {
            char* end;const char* text=argv[++i];unsigned long long value=strtoull(text,&end,0);
            if(!*text || *end || value<0x80003100u || value>=0x81800000u || (value&3u))return 2;
            replay_pad_read=(u32)value;
        }
#ifdef GCNLLR_NATIVE_DEBUG
        else if (!strcmp(argv[i],"--review-resume-field") && i+1<argc && !machine.review_field) {
            char* end;const char* text=argv[++i];unsigned long long value=strtoull(text,&end,10);
            if(!*text || *end || !value || value>=UINT32_MAX)return 2;
            machine.review_field=(u32)value;
        }
#endif
        else if (!strcmp(argv[i],"--session-record") && i+1<argc && !session.record) session.record=argv[++i];
        else if (!strcmp(argv[i],"--session-replay") && i+1<argc && !session.replay) session.replay=argv[++i];
        else if (!strcmp(argv[i],"--replay-verify-full")) session.options.verify_full=true;
        else if (!strcmp(argv[i],"--replay-inputs-only")) session.options.inputs_only=true;
        else if ((!strcmp(argv[i],"--replay-until-field") || !strcmp(argv[i],"--replay-paced-from-field")) && i+1<argc) {
            const bool until=!strcmp(argv[i],"--replay-until-field");
            char* end;const char* text=argv[++i];unsigned long long value=strtoull(text,&end,10);
            if(!*text || *end || !value)return 2;
            if(until)session.options.until_field=value;else session.options.paced_from_field=value;
        }
        else if (!strcmp(argv[i],"--module") && i+1<argc) module_path=argv[++i];
        else if (!strcmp(argv[i],"--disc") && i+1<argc) disc=argv[++i];
        else if (!strcmp(argv[i],"--sram") && i+1<argc) sram_path=argv[++i];
#ifdef GCNLLR_GAME_STATE
        else if (!strcmp(argv[i],"--state-card-a") && i+1<argc && !state_card) state_card=argv[++i];
        else if (!strcmp(argv[i],"--checkpoint-id") && i+1<argc && !checkpoint_id) checkpoint_id=argv[++i];
        else if (!strcmp(argv[i],"--start-state") && i+1<argc && !start_state) {
            start_state=argv[++i];start_paused=true;
        }
#endif
#ifdef GCNLLR_RECOMP_NETPLAY
        else if (!strcmp(argv[i],"--netplay-blank-card-a")) netplay_blank_card=true;
        else if (!strcmp(argv[i],"--netplay-pipe") && i+2<argc && !netplay_pipe[0]) {
            netplay_pipe[0]=argv[++i];netplay_pipe[1]=argv[++i];
        }
        else if (!strcmp(argv[i],"--netplay") && i+7<argc && !netplay_args[0]) {
            for(unsigned j=0;j<7;j++)netplay_args[j]=argv[++i];
        }
#endif
#ifdef GCNLLR_RECOMP_ROLLBACK
        else if (!strcmp(argv[i],"--netplay-pad-entry") && i+1<argc && !rollback_pad_entry) {
            char* end;
            const unsigned long address=strtoul(argv[++i],&end,0);
            if(*end || address<0x80003100u || address>=0x81800000u || (address&3u))return 2;
            rollback_pad_entry=(u32)address;
        }
#endif
        else if ((!strcmp(argv[i],"--card-a") || !strcmp(argv[i],"--card-b")) && i+1<argc) {
            const unsigned slot=!strcmp(argv[i],"--card-b");card_paths[slot]=argv[++i];
        }
        else if (!strcmp(argv[i],"--graphics") && i+2<argc) {data=argv[++i];cache=argv[++i];}
        else {fprintf(stderr,"usage: gcnllr-native-reset IPL.bin [--boot|--play|--menu] [--show-bios] [--disc ISO] [--module ABSOLUTE_NATIVE_LIBRARY] [--graphics DATA CACHE] [--sram FILE] [--card-a FILE] [--card-b FILE] [--hidden] [--mute] [--unpaced] [--debug-port PORT] [--start-paused] [--hold-for-query] [--dispatch-limit N] [--guest-seconds N] [--session-record DIR | --session-replay DIR [--replay-until-field N] [--replay-paced-from-field N]] [--replay-verify-full] [--replay-inputs-only]\n");return 2;}
    }
    if ((start_paused || hold_for_query) && !debug_port) return 2;
    if (menu && (play || disc || !data || !cache)) {
        fprintf(stderr,"[system-native] --menu requires firmware-only input and graphics paths\n");
        return 2;
    }
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
    const bool title_provider=true;
#else
    const bool title_provider=module_path!=NULL;
#endif
    if (replay_pad_read && (!debug_port || !title_provider || !disc)) return 2;
    if (play && (!disc || !title_provider || !data || !cache)) return 2;
#if GCNLLR_HLE_BOOT
    if(!play || menu) {
        fprintf(stderr,"[system-boot] this build requires a game disc\n");
        return 2;
    }
    show_bios=false;
#endif
    machine.skip_bios=play && !show_bios;
    if(play && !GCNLLR_HLE_BOOT)fprintf(stderr,"[system-boot] BIOS presentation %s\n",machine.skip_bios ? "skipped":"enabled");
#ifdef GCNLLR_GAME_STATE
    if((start_state || state_card) && (!checkpoint_id || session.replay || session.record))return 2;
    if(start_state && state_card)return 2;
    if(checkpoint_id) {
        const size_t digits=2u*sizeof(machine.checkpoint_build);
        if(!play || !debug_port || sram_path || card_paths[0] || card_paths[1] ||
           strlen(checkpoint_id)!=digits || strspn(checkpoint_id,"0123456789abcdefABCDEF")!=digits)return 2;
        for(size_t i=0;i<sizeof(machine.checkpoint_build);i++) {
            const char hex[]={checkpoint_id[i*2],checkpoint_id[i*2+1],0};
            machine.checkpoint_build[i]=(u8)strtoul(hex,NULL,16);
        }
    }
#endif
#ifdef GCNLLR_RECOMP_NETPLAY
    if(netplay_blank_card && !netplay_args[0])return 2;
    if(netplay_pipe[0] && !netplay_args[0])return 2;
    if(netplay_args[0] && session.replay && replay_pad_read)return 2;
    if(netplay_args[0] && (!play || sram_path || card_paths[0] || card_paths[1])) {
        fprintf(stderr,"[netplay] a network match requires its own volatile console settings\n");
        return 2;
    }
#endif
#ifdef GCNLLR_RECOMP_ROLLBACK
    if(netplay_blank_card || (netplay_args[0] && session.replay) ||
       (netplay_args[0] && (!rollback_pad_entry || replay_pad_read)) ||
       (rollback_pad_entry && !netplay_args[0]))return 2;
#endif
    /* Gameplay Diagnostics session (machine_session.inc). */
    const char* const* session_netplay=NULL;
    bool session_blank_card=false;
#ifdef GCNLLR_RECOMP_NETPLAY
    if(netplay_args[0]) {session_netplay=netplay_args;session_blank_card=netplay_blank_card;}
#endif
#ifdef GCNLLR_NATIVE_DEBUG
    if(machine.review_field) {
        if(!session.replay || !debug_port || session_netplay || start_paused || replay_pad_read ||
           session.options.inputs_only || session.options.until_field || session.options.paced_from_field)
            return 2;
        session.options.paced_from_field=machine.review_field+1u;
    }
#endif
    if((session.record && session.replay) || (session.replay && (!play || !disc)) ||
       ((session.options.until_field || session.options.paced_from_field || session.options.inputs_only) &&
        !session.replay)) {
        fprintf(stderr,"[session] --session-replay needs a --play disc session and excludes --session-record; replay options need --session-replay\n");
        return 2;
    }
    /* Playback reports (and the replay's new renderer cache) go to the
     * launcher's session directory, as the exit records do. Without one the
     * session creates <profile>/sessions/replay-<id> beside the recording;
     * never the working directory. */
    if(session.replay) {
        const char* reports=getenv("GCNLLR_SESSION_DIRECTORY");
        if(reports && *reports)session.options.report_directory=reports;
    }
    if(session.record && (!play || !disc)) {
        fprintf(stderr,"[session-record] firmware-only sessions are not recorded\n");
        session.record=NULL;
    }
    if(session.replay && (sram_path || card_paths[0] || card_paths[1])) {
        fprintf(stderr,"[session-replay] the recorded console media are used; --sram/--card-a/--card-b are not opened\n");
        sram_path=card_paths[0]=card_paths[1]=NULL;
    }
#ifdef GCNLLR_GAME_STATE
    if(session.record && start_state) {
        fprintf(stderr,"[session-record] a session starting from a checkpoint is not recorded (playback starts at power-on)\n");
        session.record=NULL;
    }
#endif
#ifdef GCNLLR_RECOMP_ROLLBACK
    if(session.record && netplay_args[0]) {
        fprintf(stderr,"[session-record] rollback netplay re-simulates past ticks; this match is not recorded\n");
        session.record=NULL;
    }
#endif
    GcnSessionHeaderLine session_lines[GCN_SESSION_HEADER_LINES+GCN_SESSION_RENDER_LINES];
    size_t session_line_count=0;
    const char* aspect=getenv("GCNLLR_DISPLAY_PIXEL_ASPECT");
    if(aspect) {
        char* end;
        const unsigned long address=strtoul(aspect,&end,0);
        if(!disc || !title_provider || !data || *end || address<0x80003100ul ||
           address>=0x81800000ul || address%4u) {
            fprintf(stderr,"[system-native] invalid title display pixel-aspect address\n");
            return 2;
        }
        machine.pixel_aspect_address=(u32)address;
    }
    if (!play && !menu) {
        if (!dispatch_limit) dispatch_limit=5000000u;
        if (!guest_seconds) guest_seconds=8;
    }
    u8* raw = NULL;
#if !GCNLLR_HLE_BOOT
    FILE* file = fopen(argv[1], "rb");
    if (!file) return 2;
    raw = malloc(0x200000u);
    if (!raw) { fclose(file); return 2; }
    size_t count = fread(raw, 1, 0x200000u, file);
    int extra = fgetc(file);
    fclose(file);
    if (count != 0x200000u || extra != EOF) {free(raw);return 2;}
#endif
#if GCNLLR_FIRMWARE_CPU_MODULE
    if(!module_path) {
        fprintf(stderr,"[system-native] this build requires its native firmware module\n");
        free(raw);
        return 2;
    }
#endif
    if(module_path) {
        char game_id[6];FILE* image=disc ? fopen(disc,"rb"):NULL;
        const bool identified=image && fread(game_id,1,sizeof(game_id),image)==sizeof(game_id);
        if(image)fclose(image);
        if(identified) {
#if GCNLLR_FIRMWARE_CPU_MODULE && defined(GCNLLR_FUNCTION_NATIVE_CPU)
            machine.module=gcn_native_module_open_for_embedded_title(module_path,game_id,gcn_native_firmware_ipl_hash());
#else
            machine.module=gcn_native_module_open(module_path,game_id);
#endif
        } else if(!disc) {
            machine.module=gcn_native_module_open_bios(module_path,gcn_native_firmware_ipl_hash());
        }
        if(!machine.module) {free(raw);return 2;}
        machine.cpu=gcn_native_module_cpu(machine.module);
    } else {
        machine.cpu=&machine.fallback_cpu;
        if(!cpu_init(machine.cpu)){free(raw);return 2;}
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
        if(disc && gcn_native_address_space_open(&machine.function_memory,machine.cpu->ram_size)) {
            free(machine.cpu->ram);
            machine.cpu->ram=machine.function_memory.mem1;
        }
#endif
    }
    GcnSessionMedia session_media={0};
    if(session.record || session.replay)
        session_line_count=session_header(&session,module_path,disc,session_netplay,session_blank_card,
            replay_pad_read,session_lines);
    if(session.replay &&
       (!gcn_session_replay_begin(session.replay,session_lines,session_line_count,&session.options,&session_media) ||
        !gcn_session_verify_disc(disc) || !session_replay_ticks(&machine,session_netplay!=NULL) ||
        !session_render_cache(&cache))) {
        gcn_session_close(0,0);
        free(raw);machine_cpu_free(&machine);
        return gcn_session_exit_code(2);
    }
    GcnFirmwareConfig config = {0};
    config.cpu = machine.cpu;
    config.scrambled_ipl = raw;
    config.hle_boot = GCNLLR_HLE_BOOT;
    config.ipl_size = raw ? 0x200000u:0;
    config.user = &machine;
    config.exi_irq = exi_irq;
    config.written = image_written;
#ifdef GCNLLR_NATIVE_DEBUG
    config.link_idle = service_peer_pause;
#endif
    config.memory_card[0]=card_paths[0];config.memory_card[1]=card_paths[1];
    config.sram_path=sram_path;
#ifdef GCNLLR_RECOMP_NETPLAY
    if(netplay_args[0])config.fixed_rtc=0x120B1E00u;
    config.volatile_card_a=netplay_blank_card;
#endif
    if(session.replay) {
        /* Recorded console media in volatile stores: nothing is persisted. */
        for(u32 slot=0;slot<2;slot++) {
            config.volatile_card_image[slot]=session_media.card[slot].data;
            config.volatile_card_size[slot]=session_media.card[slot].size;
        }
        config.initial_sram=session_media.sram;
        config.initial_rtc=session_media.rtc_counter;
        config.initial_rtc_running=session_media.rtc_running!=0;
        config.fixed_rtc=0;config.volatile_card_a=false;
    }
#ifdef GCNLLR_GAME_STATE
    u8* seed=NULL;
    if(state_card) {
        FILE* in=fopen(state_card,"rb");
        if(!in || fseek(in,0,SEEK_END))return 2;
        const long bytes=ftell(in);
        if(bytes<0x80000 || bytes>0x1000000 || (bytes&(bytes-1)) || fseek(in,0,SEEK_SET) ||
           !(seed=malloc((size_t)bytes)) || fread(seed,1,(size_t)bytes,in)!=(size_t)bytes)return 2;
        fclose(in);
        config.volatile_card_image[0]=seed;
        config.volatile_card_size[0]=(u32)bytes;
    }
#endif
    machine.firmware = gcn_recompcore_firmware_create(&config);
#ifdef GCNLLR_GAME_STATE
    free(seed);
#endif
    free(raw);
    if (!machine.firmware
#if !GCNLLR_HLE_BOOT
        || !gcn_native_firmware_identity(machine.firmware)
#endif
    ) {
        fprintf(stderr, "[system-native] firmware identity mismatch\n");
        gcn_recompcore_firmware_destroy(machine.firmware);
        machine_cpu_free(&machine);
        return 2;
    }
    CPUState* cpu = machine.cpu;
    cpu->external_user_data = &machine;
    cpu->external_read = read_io;
    cpu->external_write = write_io;
    cpu->external_pointer = external_pointer;
    cpu->spr_read = spr_read;
    cpu->spr_write = spr_write;
    cpu->instruction_fallback = unsupported_instruction;
    cpu->cache_control = cache_control;
    gcn_recompcore_firmware_reset_cpu(machine.firmware);
    gcn_native_module_state_loaded(machine.module);
    gcn_native_module_set_boundary(machine.module,module_boundary,&machine);
    dol_interrupts_init(&machine.interrupts);
    gcn_native_peripherals_init(&machine.peripherals);
    machine.peripherals.written=image_written;
    machine.peripherals.writing=image_writing;
    machine.peripherals.written_user=&machine;
    machine.host_graphics.pad.stick_x=machine.host_graphics.pad.stick_y=128;
    machine.host_graphics.pad.substick_x=machine.host_graphics.pad.substick_y=128;
    session_si_input(&machine,&machine.admitted);
    if(!session.replay)machine.session_script=session_script_open(getenv("GCNLLR_TEST_INPUT_SCRIPT"));
    if(machine.session_script) {
        machine.session_script->hidden=hidden;
        machine.session_script->hidden_match=hidden && muted && session_netplay!=NULL;
    }
    if(getenv("GCNLLR_PREPARE_MEDIA") && !machine.session_script) {
        fprintf(stderr,"Unable to start the menu capture script.\n");
        gcn_recompcore_firmware_destroy(machine.firmware);
        machine_cpu_free(&machine);
        return 2;
    }
#ifdef GCNLLR_NATIVE_AUDIO_HOST
    if (!gcn_native_audio_host_start(muted,unpaced)) {
        fprintf(stderr,"[system-native] audio host initialization failed\n");
        gcn_recompcore_firmware_destroy(machine.firmware);machine_cpu_free(&machine);return 2;
    }
    gcn_native_audio_host_suppress(machine.skip_bios);
#else
    (void)muted;(void)unpaced;
#endif
    if (disc && !gcn_native_peripherals_mount(&machine.peripherals,disc)) {
        fprintf(stderr,"[system-native] disc mount failed\n");
        gcn_recompcore_firmware_destroy(machine.firmware);machine_cpu_free(&machine);return 2;
    }
#if defined(GCNLLR_LOAD_PHASE) && defined(GCNLLR_RESIDENT_FILES)
    if(disc && !gcn_native_peripherals_resident(&machine.peripherals,resident_spans,
           sizeof(resident_spans)/sizeof(*resident_spans),function_resident_load,&machine))
        fprintf(stderr,"[native-di] resident files unavailable, using normal DVD reads\n");
#endif
    gcn_native_graphics_init(&machine.graphics,cpu,machine.pi);
    machine.graphics.frame_cost=&machine.frame_cost;
    gcn_hitch_reset();
    machine.graphics.guest_cycles=&machine.clock.absolute_cycles;
    gcn_frame_cost_init(&machine.frame_cost);
    machine.graphics.written=image_written;machine.graphics.written_user=&machine;
    if(data && GCNLLR_MEMORY_WATCH)machine.memory_watch=gcn_memory_watch_open(cpu->ram,cpu->ram_size);
    machine.graphics.memory_watch=machine.memory_watch;
    if(data && GCNLLR_RESIDENT_XFB) {
#if GCNLLR_GX_ONE_COPY
        if(gcn_native_module_memory_mode(machine.module)==GCN_NATIVE_MEMORY_MODE_EAGER) {
            fprintf(stderr,"[system-native] host-owned FIFO requires memory range observations\n");
            gcn_native_peripherals_close(&machine.peripherals);
            gcn_recompcore_firmware_destroy(machine.firmware);machine_cpu_free(&machine);return 2;
        }
#endif
        u8* pages=GCNLLR_PROTECTED_XFB_MEMORY || !machine.module ? machine.resident_flags :
            gcn_native_module_memory(machine.module,memory_prepare,&machine);
        if(!pages || !gcn_native_graphics_residency(&machine.graphics,pages,GCN_NATIVE_MEMORY_PAGE_COUNT)) {
            fprintf(stderr,"[system-native] CPU module lacks required memory observation contract\n");
            gcn_recompcore_firmware_destroy(machine.firmware);machine_cpu_free(&machine);return 2;
        }
        if(GCNLLR_PROTECTED_XFB_MEMORY) {
            u8* views[]={cpu->ram};
            if(gcn_native_module_memory_mode(machine.module)!=GCN_NATIVE_MEMORY_MODE_EAGER ||
               !gcn_native_graphics_protect_aliases(&machine.graphics,views,1)) {
                fprintf(stderr,"[system-native] protected XFB requires an eager CPU view with working page protection\n");
                gcn_native_peripherals_close(&machine.peripherals);
                gcn_recompcore_firmware_destroy(machine.firmware);machine_cpu_free(&machine);return 2;
            }
        }
        gcn_native_memory_bind(pages,memory_prepare,&machine);
    }
    fprintf(stderr,"[system-xfb] provider=%s\n",machine.graphics.resident ? "resident/observed-memory":"eager MEM1");
    fprintf(stderr,"[system-memory-cache] requested=%u available=%u active=%u\n",
        GCNLLR_MEMORY_WATCH!=0,gcn_memory_watch_available(),machine.memory_watch!=NULL);
    gcn_cp_set_irq(&machine.graphics.cp,cp_irq,&machine);
    gcn_pe_set_irq(&machine.graphics.pe,pe_irq,&machine);
    if (data) {
#ifdef GCNLLR_NATIVE_RENDERER
#ifdef GCNLLR_SOFTWARE_GRAPHICS
        if(!gcnllr_software_gx_bind_display_v1(gcnllr_display_get_api(GCNLLR_DISPLAY_ABI))) {
            fprintf(stderr,"[system-native] software presenter binding failed\n");
            gcn_native_peripherals_close(&machine.peripherals);
            gcn_recompcore_firmware_destroy(machine.firmware);machine_cpu_free(&machine);return 2;
        }
        fprintf(stderr,"[system-graphics] provider=%s display=%s\n",
            gcnllr_software_gx_identity_v1(),gcnllr_sdl_display_identity_v1());
#endif
#ifndef GCNLLR_SOFTWARE_GRAPHICS
        // This executable owns provider selection; the shared graphics library
        // is deliberately compiled without a native-renderer selection macro.
        gcnllr_native_gx_set_hitch_sink(gcn_hitch_record,gcn_hitch_count);
        machine.graphics.ui_transform=gcnllr_native_gx_ui_transform;
#endif
        if (!gcn_native_graphics_start(&machine.graphics,gcnllr_native_gx_get_api(GCNLLR_NATIVE_GX_ABI),data,cache,hidden)) {
            fprintf(stderr,"[system-native] native renderer initialization failed\n");
            gcn_native_peripherals_close(&machine.peripherals);
            gcn_recompcore_firmware_destroy(machine.firmware);machine_cpu_free(&machine);return 2;
        }
#else
        fprintf(stderr,"[system-native] this build has no native renderer\n");return 2;
#endif
    }
#ifdef GCNLLR_GBA_LINK
    const char* local_ports=getenv("GCNLLR_HANDHELD_MASK");
#ifdef GCNLLR_GBA_ACCESSORY_PORT
    const unsigned accessory=GCNLLR_GBA_ACCESSORY_PORT-1;
    const unsigned bit=1u<<accessory;
    const unsigned port_mask=local_ports && strtoul(local_ports,NULL,10)==bit ? bit : 0;
    machine.blocked_local_ports=~((bit-1u)|port_mask);
#else
    const unsigned all_ports=(1u<<GCNLLR_GBA_PORTS)-1u;
    unsigned port_mask=all_ports;
    if(disc && !session_netplay && local_ports && *local_ports) {
        if(!strcmp(local_ports,"pad")) {
            port_mask=0;
            machine.blocked_local_ports=~1u;
        } else {
            char* end=NULL;
            unsigned long selected=strtoul(local_ports,&end,10);
            if(!*end && selected<=all_ports) {
                port_mask=(unsigned)selected;
#ifndef GCNLLR_GCMB
                machine.blocked_local_ports=~port_mask;
#endif
            }
        }
    }
#endif
#ifdef GCNLLR_GCMB
    machine.blocked_local_ports=~(GCNLLR_GBA_PAD_PORTS|port_mask);
#endif
    if(disc && port_mask) {
        /* A handheld library built from other declarations is refused before use. */
        if(gba_host_abi_version()!=GBA_HOST_ABI_VERSION) {
            fprintf(stderr,"[handheld] library ABI %u does not match this build (%u)\n",
                    (unsigned)gba_host_abi_version(),(unsigned)GBA_HOST_ABI_VERSION);
            machine.handhelds=NULL;
        } else {
#ifdef GCNLLR_GBA_ACCESSORY_PORT
            machine.handhelds=gba_host_create_accessory(accessory,GCNLLR_GBA_ID,hidden,muted);
#ifdef GCNLLR_READER
            int reader_keys[10]={0};
            const bool reader_pad=gcn_reader_input(accessory,reader_keys);
            gba_host_reader_files(machine.handhelds,gcn_reader_load,reader_keys,reader_pad);
#endif
#else
            machine.handhelds=gba_host_create_ports(port_mask,GCNLLR_GBA_ID,hidden,muted);
#endif
        }
        if(!machine.handhelds) {
            audio_stop(&machine);
            gcn_native_graphics_stop(&machine.graphics);
            gcn_native_peripherals_close(&machine.peripherals);
            gcn_recompcore_firmware_destroy(machine.firmware);
            machine_cpu_free(&machine);
            return 2;
        }
        machine.peripherals.devices=(GcnSiDevices){handheld_transfer,handheld_finish,&machine,port_mask};
#ifdef GCNLLR_GCMB
        // Wait for the game's power-on prompt. Already powered devices
        // do not produce the connection edge that cartridge games expect.
        machine.cartridge_ports=port_mask;
        machine.peripherals.devices.ports=0;
#endif
        machine.peripherals.link_observer=handheld_norep;machine.peripherals.link_observer_user=&machine;
        for(unsigned i=0;i<GCN_LINK_PORTS;++i)
            if(port_mask&(1u<<i))machine.link_events.ports=i+1;
        gba_host_set_stage_observer(machine.handhelds,handheld_stage,&machine);
    }
#endif
    gcn_mi_init(&machine.mi);
    gcn_vi_init(&machine.video);
    gcn_vi_set_irq(&machine.video,video_irq,&machine);
    gcn_vi_set_si_poll_hook(&machine.video,si_poll,&machine);
    gcn_vi_set_field_hook(&machine.video,field_present,&machine);
    gcn_vi_set_scanout_hook(&machine.video,scanout_present,&machine);
    machine.pi[0x2C / 4] = 0x246500B1u;
    machine.spr[287] = 0x00083214u;
    gcn_native_clock_init(&machine.clock_registers);
    bluewake_cycle_domain_init(&machine.clock, GCNLLR_NATIVE_CYCLE_CAP, advance, deadline, &machine);
    if(!audio_start(&machine,GCNLLR_HLE_BOOT ? NULL:argv[1])) {
        fprintf(stderr,"[system-native] common audio/DSP initialization failed\n");
        write_session_records(&machine);
        gcn_native_peripherals_close(&machine.peripherals);
        audio_stop(&machine);gcn_recompcore_firmware_destroy(machine.firmware);machine_cpu_free(&machine);return 2;
    }
#if GCNLLR_INDEPENDENT_SERVICES
    if(!gcn_domains_init(&machine.domains,machine.clock.absolute_cycles,
            domain_advance,domain_deadline,&machine))machine.failed=true;
    fprintf(stderr,"[system-services] provider=%s fixed-build-selection=1 native-video-reads=%u\n",gcn_domains_identity(),GCNLLR_NATIVE_VIDEO_READS);
#else
    const GcnNativeSchedulerMode scheduler_mode=GCNLLR_SCHEDULER_HLE?
        GCN_NATIVE_SCHEDULER_LAGGED:GCN_NATIVE_SCHEDULER_IMMEDIATE;
    if(!gcn_native_scheduler_init(&machine.scheduler,scheduler_mode,machine.clock.absolute_cycles,
            advance_devices,device_deadline,&machine))machine.failed=true;
    fprintf(stderr,"[system-scheduler] provider=%s fixed-build-selection=1\n",
        gcn_native_scheduler_identity(&machine.scheduler));
#endif
    fprintf(stderr,"[system-native] audio-provider=common-AI/ARAM/AID dsp=%s\n",GCNLLR_DSP_PROVIDER_NAME);
    fprintf(stderr, "[system-native] initial pc=%08X boot=%s cpu-abi=%u\n",
            cpu->pc, gcn_native_firmware_ipl_hash(), GXRUNTIME_CPU_ABI_VERSION);
    fprintf(stderr,"[system-clock] cap=%u deadlines=VI/SI,DSP,PCM,DEC,GPU native-boot-chassis=1\n",GCNLLR_NATIVE_CYCLE_CAP);
    const GcnNativeModuleFastConfig fast={&machine.failed,&machine.clock_registers.decrementer_pending,
        &machine.interrupts.pi_cause,&machine.interrupts.pi_mask,
        machine.graphics.renderer?module_gather_word:NULL,machine.graphics.renderer?module_gather_bytes:NULL,
        GCNLLR_NATIVE_SDK!=0,true,GCNLLR_TITLE_MATH_HLE!=0};
    if(!gcn_native_module_set_fast_paths(machine.module,&fast))machine.failed=true;
#if GCNLLR_FIRMWARE_SERVICES
    const GcnFirmwareServices fs={&machine,firmware_service_write,firmware_service_fifo,
#if GCNLLR_FIRMWARE_SPANS
        firmware_service_prepare,firmware_service_commit
#else
        NULL,NULL
#endif
    };
#if GCNLLR_LOCAL_FIRMWARE_SERVICES
    const GcnFirmwareServicesApi* local_services=gcn_native_module_services(machine.module);
    if(!local_services) {
        fprintf(stderr,"[system-firmware-services] selected module-native provider missing or invalid\n");
        machine.failed=true;
    } else local_services->bind(machine.graphics.renderer?&fs:NULL);
    fprintf(stderr,"[system-firmware-services] provider=module-native fixed-CPU-MEM1=1 board-effects=callbacks\n");
#else
    gcn_firmware_services_bind(machine.graphics.renderer?&fs:NULL);
    fprintf(stderr,"[system-firmware-services] provider=BIOS-SDK caller group original-native-fallback=1 batched-writes=%u\n",GCNLLR_FIRMWARE_SPANS);
#endif
#else
    fprintf(stderr,"[system-firmware-services] provider=original native BIOS bodies\n");
#endif
/* Bind the immutable execution provider to this same CPU/MEM1 before reset
 * starts retiring. Unsupported addresses retain their original static bodies. */
#if GCNLLR_FIRMWARE_CPU_MODULE
    if(!gcn_native_module_firmware_bind(machine.module,gcn_native_firmware_ipl_hash(),
#if GCNLLR_FIRMWARE_SERVICES
            gcn_firmware_services_call
#else
            NULL
#endif
    ,
#if GCNLLR_FIRMWARE_NATIVE_GX && !GCNLLR_FIRMWARE_INLINE_GX
    firmware_boundary
#else
    boot_boundary
#endif
    ,&machine)){fprintf(stderr,"[system-native] required firmware execution module is unavailable\n");machine.failed=true;}
#endif
#ifdef GCNLLR_GAME_STATE
    if(start_state && !machine.failed &&
       !machine_load_checkpoint(&machine,gcnllr_native_gx_get_checkpoint_api(GCNLLR_NATIVE_GX_CHECKPOINT_ABI),start_state,true)) {
        fprintf(stderr,"[system-native] startup checkpoint could not be loaded\n");
        machine.failed=true;
    }
#endif
    if (debug_port) {
#ifdef GCNLLR_NATIVE_DEBUG
        GcnNativeDebugConfig dc={cpu,&machine,debug_state,debug_input,debug_disc,debug_xfb,
                                       debug_controller,debug_write_ram,debug_resize_window,&machine.frame_cost,replay_pad_read!=0};
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
        dc.keyboard_mouse=debug_keyboard_mouse;
#endif
#ifdef GCNLLR_GAME_STATE
        if(checkpoint_id)dc.state_file=debug_state_file;
#endif
#ifdef GCNLLR_RECOMP_ROLLBACK
        dc.rollback_hold=rollback_hold;
#endif
#if defined(GCNLLR_NATIVE_RENDERER) && !defined(GCNLLR_SOFTWARE_GRAPHICS)
        dc.request_present=debug_request_present;dc.take_present=debug_take_present;dc.fullscreen=debug_fullscreen;
#endif
        static GcnDevRings dev_rings;
        dev_rings=(GcnDevRings){&machine.dev_counters,&machine.dev_exceptions,&machine.dev_misses,
            .native_instructions_collected=GCNLLR_NATIVE_INSTRUCTION_STATE};
        dc.dev_rings=&dev_rings;
        dc.preparing_review=machine.review_field!=0;
#ifdef GCNLLR_GBA_LINK
        if(machine.link_events.ports)dc.link_events=&machine.link_events;
#ifdef GCNLLR_READER
        dc.reader=reader_control;
        dc.reader_card=reader_card;
#endif
#endif
        machine.debug=gcn_native_debug_start(&dc,debug_port);
#ifdef GCNLLR_GAME_STATE
        if(start_state && !machine.failed)gcn_native_debug_review_ready(machine.debug);
#endif
        if (start_paused) gcn_native_debug_set_paused(machine.debug,true);
        if (!machine.debug) {fprintf(stderr,"[system-native] debug listener failed\n");machine.failed=true;}
        else fprintf(stderr,"[system-native] localhost debug-port=%u\n",gcn_native_debug_port(machine.debug));
        if(replay_pad_read) {
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
            machine.function_replay=replay_pad_read==dr_native_dol_observed_entry;
            const bool observed=machine.function_replay;
#else
            const bool observed=gcn_native_module_watch_entry(machine.module,replay_pad_read,debug_replay_tick,&machine);
#endif
            if(!observed) {
                fprintf(stderr,"[system-native] replay entry is not in the selected CPU provider\n");machine.failed=true;
            }
        }
#else
        fprintf(stderr,"[system-native] no debug transport in this build\n");machine.failed=true;
#endif
    }
    if(session.replay && !machine.failed) {
        /* The adapter (a warning) and the render profile settled at graphics
         * start, then the hook: draws follow the recorded renderer path from
         * the first guest draw. */
        const GcnSessionHeaderLine gpu=session_gpu(&session);
        const GcnSessionHeaderLine profile=session_render_profile(&session,data!=NULL);
        if(!gcn_session_check(&gpu) || !gcn_session_check(&profile) || !session_render_hook(true))machine.failed=true;
    }
    if(session.record && !machine.failed) {
        /* Capture the console media exactly as the guest will first see them. */
        GcnFirmwareMedia opened;
        GcnSessionMedia media={0};
        if(gcn_recompcore_firmware_media(machine.firmware,&opened)) {
            memcpy(media.sram,opened.sram,sizeof(media.sram));
            media.rtc_counter=opened.rtc_counter;media.rtc_running=opened.rtc_running;
            for(u32 slot=0;slot<2;slot++) {
                media.card[slot].data=opened.card[slot];
                media.card[slot].size=opened.card_size[slot];
            }
        }
        session_lines[session_line_count]=session_gpu(&session);
        session_lines[session_line_count+1]=session_render_profile(&session,data!=NULL);
        /* The renderer prepared its cache in graphics start; no guest draw yet. */
        session_render_start(data!=NULL);
        if(gcn_session_record_begin(session.record,session_lines,session_line_count+GCN_SESSION_RENDER_LINES,&media,
                                    &session.options)) {
            gcn_session_hash_disc_async(disc);
            (void)session_render_hook(true);  /* a refusal stops the recording (X ... renderer) */
        }
    }
#ifdef GCNLLR_RECOMP_NETPLAY
    if(netplay_args[0] && !machine.failed) {
        machine.netplay.pipe_handles[0]=netplay_pipe[0];
        machine.netplay.pipe_handles[1]=netplay_pipe[1];
        if(!gcn_netplay_open(&machine.netplay,netplay_args,netplay_blank_card,session.replay!=NULL)) {
            fprintf(stderr,"[netplay] could not open the match input provider\n");
            machine.failed=true;
        } else {
            machine.netplay_view=(GcnNetplayView){0,0,1,1,0};
#if !defined(GCNLLR_FUNCTION_NATIVE_CPU) || defined(GCNLLR_RECOMP_ROLLBACK)
            netplay_wait_for_start(&machine);
#endif
            GcnSessionInput seats={0};
            for(u32 port=0;port<GCN_SI_CHANNELS;port++)session_set_port(&seats,port,NULL,false);
            for(u32 slot=0;slot<machine.netplay.count;slot++)
                session_set_port(&seats,machine.netplay.ports[slot],&machine.netplay.pads[slot],false);
            if(!admit_pads(&machine,'S',&seats))machine.failed=true;
#ifdef GCNLLR_RECOMP_ROLLBACK
            if(!machine.failed && !machine.quit && !rollback_open(&machine,rollback_pad_entry)) {
                fprintf(stderr,"[netplay-rollback] could not open the verified game tick boundary\n");
                machine.failed=true;
            }
#endif
        }
    }
#endif
#if GCNLLR_HLE_BOOT
    DiscBoot loader={0};
    loader.done=machine.title_entered;
    if(!loader.done && !machine.failed && !disc_boot_start(&machine,&loader)) {
        fprintf(stderr,"[system-boot] disc initialization failed\n");
        machine.failed=true;
    }
#endif
    while (!machine.failed && !machine.quit &&
           (!dispatch_limit || machine.dispatches < dispatch_limit) &&
           (!guest_seconds || machine.clock.absolute_cycles < 486000000ull * guest_seconds)) {
#ifdef GCNLLR_NATIVE_DEBUG
        if (machine.debug) {
            if (!(machine.dispatches&127u) || gcn_native_debug_paused(machine.debug)) {
                gcn_frame_phase(&machine.frame_cost,GCN_FRAME_DEBUG);
                gcn_native_debug_pump(machine.debug);
                gcn_frame_phase(&machine.frame_cost,GCN_FRAME_HOST);
            }
            if (gcn_native_debug_quit(machine.debug)) break;
            if (gcn_native_debug_paused(machine.debug)) {
                if (!gcn_native_audio_host_pause()) {
                    machine.failed=true;
                    break;
                }
                if(!service_review_pause(&machine))break;
                gcn_frame_phase(&machine.frame_cost,GCN_FRAME_DEBUG);
#ifdef GCNLLR_RECOMP_NETPLAY
                if(machine.netplay.session)rnet_session_pump(machine.netplay.session);
#endif
                gcn_native_debug_idle();
                gcn_frame_phase(&machine.frame_cost,GCN_FRAME_HOST);
                continue;
            }
        }
#endif
#ifdef GCNLLR_RECOMP_ROLLBACK
        if(machine.rollback && (cpu->pc&~0x40000000u)==machine.rollback->entry &&
           !rollback_admit(&machine))break;
#endif
#if GCNLLR_HLE_BOOT
        if(!loader.done && cpu->pc==DISC_BOOT_RETURN && !disc_boot_next(&machine,&loader)) {
            fprintf(stderr,"[system-boot] failed apploader stage %u, result %08X\n",loader.stage,cpu->gpr[3]);
            machine.failed=true;
            break;
        }
#else
        if (!machine.bs1_transferred && cpu->pc == 0x81300000u) {
            const u8* bytes;
            if(!gcn_native_memory_prepare_pointer(cpu->ram,cpu->ram_size,cpu->ram+0x1300000u,0x16ffe0u,false))break;
            machine.bs1_transferred = gcn_recompcore_firmware_rom(machine.firmware, 0x820u, 0x16FFE0u, &bytes) &&
                !memcmp(cpu->ram + 0x1300000u, bytes, 0x16FFE0u);
            machine.bs1_crc = gcn_firmware_crc32(cpu->ram + 0x1300000u, 0x16FFE0u);
            fprintf(stderr, "[system-native] bs1-handoff pc=%08X matches-original=%u crc=%08X\n",
                    cpu->pc, machine.bs1_transferred ? 1 : 0, machine.bs1_crc);
            if (!machine.bs1_transferred) machine.failed = true;
            if (!boot || machine.failed) break;
        }
#endif
        /* Exception helpers have already installed SRR/MSR/vector state.
         * This flag only unwinds the emitting native body; carrying it into
         * the vector would repeatedly abort otherwise valid guest handlers. */
#if GCNLLR_DEVELOPMENT
        if(cpu->exception && !machine.dev_exception_recorded)
            dev_exception(&machine,GCN_EXCEPTION_INTERPRETER,cpu->pc,cpu->gpr[1],cpu->gpr[3],cpu->lr);
        machine.dev_exception_recorded=false;
#endif
        cpu->exception=0;cpu->program_exception=0;
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
        if(machine.function_fallback_requested) {
            /* Interpret at least one instruction after a miss before trying
             * another verified function boundary. Never retry the same miss. */
            machine.function_fallback_requested=false;
        } else if(function_can_enter(&machine)) {
            machine.interpreted.interpreting=false;
#if defined(GCNLLR_RECOMP_NETPLAY) && !defined(GCNLLR_RECOMP_ROLLBACK)
            /* Firmware does not drive the network input tick. Agree on the
             * profile here so a slow BIOS boot cannot idle out a live peer. */
            if(gcn_netplay_active(&machine.netplay) && !netplay_wait_for_start(&machine))break;
#endif
            if(!function_cpu_run(&machine))machine.failed=true;
            if(!machine.failed && !machine.quit)continue;
            break;
        }
#endif
        bluewake_cycle_domain_begin_turn(&machine.clock, cpu);
        bluewake_cycle_domain_prepare_dispatch(&machine.clock, cpu);
        gcn_frame_phase(&machine.frame_cost,GCN_FRAME_GUEST);
        bool dispatched=false;
#ifndef GCNLLR_FUNCTION_NATIVE_CPU
        if(!dispatched && gcn_native_module_call(machine.module)) {
            dispatched=true;
            if(!machine.title_entered) {
                begin_title_presentation(&machine);
                fprintf(stderr,"[system-native] native title entered through verified live code\n");
            }
        }
#endif
        if(!dispatched)dispatched=bluewake_chassis_dispatch_loop(cpu,cpu->pc,boot_dispatch,boot_boundary,&machine)!=0;
        gcn_frame_phase(&machine.frame_cost,GCN_FRAME_HOST);
        if (!dispatched) {
            if(machine.native_misses<32 || capture_misses)
                fprintf(stderr, "[system-native] native-miss pc=%08X\n", cpu->pc);
            const u32 offset=cpu->pc&0x1FFFFFFFu;
            if(capture_misses && offset<cpu->ram_size && gcn_native_memory_prepare_pointer(cpu->ram,cpu->ram_size,
                    cpu->ram+(offset&~127u),cpu->ram_size-(offset&~127u)<128 ? cpu->ram_size-(offset&~127u):128,false)) {
                const u32 at=offset&~127u;
                const u32 length=cpu->ram_size-at<128 ? cpu->ram_size-at:128;
                const u32 captured=cpu->pc<cpu->ram_size ? at:0x80000000u|at;
                fprintf(stderr,"[system-native-miss-bytes] address=%08X size=%u data=",captured,length);
                for(u32 i=0;i<length;i++)fprintf(stderr,"%02X",cpu->ram[at+i]);
                fprintf(stderr,"\n");
                /* Bounded compiler input for guest-installed vectors and
                 * nearby control flow. Never used as startup RAM. */
                const u32 region=offset<0x3000 ? 0:offset&~4095u;
                const u32 extent=offset<0x3000 ? 0x3000:4096;
                if(extent<=cpu->ram_size-region && gcn_native_memory_prepare_pointer(
                        cpu->ram,cpu->ram_size,cpu->ram+region,extent,false)) {
                    const u32 address=cpu->pc<cpu->ram_size ? region:0x80000000u|region;
                    fprintf(stderr,"[system-native-miss-region] address=%08X size=%u data=",address,extent);
                    for(u32 i=0;i<extent;i++)fprintf(stderr,"%02X",cpu->ram[region+i]);
                    fprintf(stderr,"\n");
                }
            }
            machine.native_misses++;
            if(!machine.interpreted.interpreting)interpreter_entered(&machine,cpu->pc,cpu->pc,255u);
#if GCNLLR_QA_STOP_ON_MISS
            machine.failed = true;
#else
#if GCNLLR_DEVELOPMENT
            const u32 miss_pc=cpu->pc;
            const u64 interpreted=machine.fallback.instructions;
#endif
            const u64 fallback_start=gcn_frame_now();
            if(!gcn_native_fallback_step(cpu,&machine.fallback))machine.failed=true;
            machine.fallback_ticks+=gcn_frame_now()-fallback_start;
            GCN_DEV(dev_miss_instructions(&machine,miss_pc,machine.fallback.instructions-interpreted));
#endif
        } else {
            machine.interpreted.interpreting=false;
            GCN_DEV(machine.dev_miss_active=false);
        }
#if GCNLLR_FIRMWARE_SERVICES
#if GCNLLR_LOCAL_FIRMWARE_SERVICES
        if(!local_services || local_services->failed())machine.failed=true;
#else
        if(gcn_firmware_services_failed())machine.failed=true;
#endif
#endif
        machine.dispatches++;
        if(dispatched)machine.native_dispatches++;
        bluewake_cycle_domain_end_turn(&machine.clock, cpu);
#if GCNLLR_INDEPENDENT_SERVICES
        /* end_turn has already credited every earned cycle and delivered due
         * events. Unrelated devices may retain lag until their own deadline
         * or observation; do not reintroduce a whole-machine barrier here. */
        if(machine.domains.dirty && !gcn_domains_credit(&machine.domains,machine.clock.absolute_cycles))machine.failed=true;
#else
        (void)scheduler_barrier(&machine);
#endif
        /* Architectural exceptions continue into guest-installed native
         * vectors. Only actual unsupported work/terminal failures stop us. */
        if (!machine.failed && dol_interrupts_external_pending(&machine.interrupts) &&
            (cpu->msr & PPC_MSR_EE)) {
            machine.external_interrupts++;
            machine.last_interrupt=dol_interrupts_pi_cause(&machine.interrupts)&dol_interrupts_pi_mask(&machine.interrupts);
            if(machine.last_interrupt&DOL_PI_CAUSE_PE_FINISH)machine.pe_finish_interrupts++;
            ppc_take_exception(cpu, 0x40u, 0x500u, cpu->pc, 0);
        }
        if (!machine.failed) gcn_native_clock_deliver(&machine.clock_registers,cpu);
    }
    /* Retire earned device work, then every submitted graphics command, before
     * the session closes: the FIFO translation thread calls the renderer-path
     * policy, which may still write rows, until the drain returns. No guest
     * command is in flight when session_finish clears the policy and ends the
     * writer (the hook itself is a plain store in the core). */
    if(!machine.failed)(void)scheduler_barrier(&machine);
    if(!machine.failed && machine.graphics.renderer && !gcn_native_graphics_drain(&machine.graphics))
        machine.failed=true;
    session_finish(&machine);
#ifdef GCNLLR_RECOMP_NETPLAY
#ifdef GCNLLR_RECOMP_ROLLBACK
    rollback_close(&machine);
#endif
    gcn_netplay_close(&machine.netplay);
#endif
#if GCNLLR_INDEPENDENT_SERVICES
    fprintf(stderr,"[system-services] provider=%s credits=%llu observations=%llu services=%llu,%llu,%llu,%llu failures=%llu\n",
        gcn_domains_identity(),(unsigned long long)machine.domains.credits,
        (unsigned long long)machine.domains.observations,
        (unsigned long long)machine.domains.services[0],(unsigned long long)machine.domains.services[1],
        (unsigned long long)machine.domains.services[2],(unsigned long long)machine.domains.services[3],
        (unsigned long long)machine.domains.failures);
    fprintf(stderr,"[system-video-reads] native=%u event-observations=%llu\n",GCNLLR_NATIVE_VIDEO_READS,
        (unsigned long long)machine.domains.event_observations);
#else
    fprintf(stderr,"[system-scheduler] provider=%s credits=%llu services=%llu deferred=%llu failures=%llu cursor=%llu now=%llu\n",
        gcn_native_scheduler_identity(&machine.scheduler),
        (unsigned long long)machine.scheduler.credits,(unsigned long long)machine.scheduler.services,
        (unsigned long long)machine.scheduler.deferred,(unsigned long long)machine.scheduler.failures,
        (unsigned long long)machine.scheduler.cursor,(unsigned long long)machine.clock.absolute_cycles);
#endif
    fprintf(stderr,"[system-depth] peeks=%llu downloads=%llu bytes=%llu batches=%llu points=%llu results=%llu late=%llu\n",
        (unsigned long long)machine.graphics.efb_peeks,(unsigned long long)machine.graphics.efb_peek_downloads,
        (unsigned long long)machine.graphics.efb_peek_download_bytes,(unsigned long long)machine.graphics.deferred_batches,
        (unsigned long long)machine.graphics.deferred_points,(unsigned long long)machine.graphics.deferred_results,
        (unsigned long long)machine.graphics.deferred_late);
    fprintf(stderr,"[system-scalar] quantized=%llu classes(0-f)=",(unsigned long long)machine.scalar_quant_device);
    for(int i=0;i<16;++i)fprintf(stderr,"%s%llu",i?",":"",(unsigned long long)machine.scalar_class[i]);
    fputs("\n[system-gather] reject(pages,link,read,break,pending,align,bounds,pointer,base,end)=",stderr);
    for(int i=0;i<10;++i)fprintf(stderr,"%s%llu",i?",":"",(unsigned long long)machine.graphics.gather_reject[i]);
    fputs("\n[system-frame] main_cycles=phase-boundaries event_pump=window-flags+SDL-type readback=queue,map,copy\n",stderr);
    gcn_native_peripherals_si_report(&machine.peripherals,stderr);
    if(!gcn_recompcore_firmware_flush(machine.firmware,machine.clock.absolute_cycles,true))machine.failed=true;
    /* Retire earned DSP work before reporting terminal counters/success. */
    u64 audio_control=0;(void)gcn_native_audio_read(machine.native_audio,0xCC00500Au,2,&audio_control);
    (void)audio_ok(&machine);
    GcnFirmwareStats stats = gcn_recompcore_firmware_stats(machine.firmware);
    fprintf(stderr,"[system-cache] native-cache-flushes=%llu\n",(unsigned long long)machine.cache_flushes);
    fprintf(stderr,"[system-card] transactions=%llu file-flushes=%llu persistence-failed=%u slots=%u,%u\n",
        (unsigned long long)stats.card_transactions,(unsigned long long)stats.card_flushes,stats.persistence_failed,
        card_paths[0]!=NULL || config.volatile_card_a,card_paths[1]!=NULL);
#ifdef GCNLLR_NATIVE_DEBUG
    /* The rings outlive the run, including a stop, until the queries finish. */
    if(hold_for_query && machine.debug) {
        fprintf(stderr,"[system-native] run ended failed=%u; holding for development queries until quit\n",machine.failed);
        fflush(stderr); /* A redirected stderr is buffered; the marker must be visible now. */
        gcn_native_debug_set_paused(machine.debug,false);
        while(!gcn_native_debug_quit(machine.debug)) {
            gcn_native_debug_pump(machine.debug);
            gcn_native_debug_idle();
        }
    }
    gcn_native_debug_stop(machine.debug);machine.debug=NULL;
#endif
    bool passed = !machine.failed && (GCNLLR_HLE_BOOT || machine.bs1_transferred) &&
                  (play ? machine.title_entered : !boot && cpu->pc == 0x81300000u);
    printf("{\"route\":\"%s\",\"passed\":%s,\"pc\":%u,"
           "\"native_dispatches\":%llu,\"cycles\":%llu,\"cpu_interpreter_instructions\":%llu,"
           "\"native_misses\":%llu,\"interpreted_addresses\":%llu,\"unsupported_instructions\":%llu,\"unsupported_io\":%llu,"
           "\"exi_dma_bytes\":%llu,\"dma_matches_original\":%s,\"dma_crc32\":%u}\n",
           GCNLLR_HLE_BOOT ? "hle-disc-play" : play ? "native-title-play" : boot ? "native-bios-diagnostic" : "real-reset-to-bs1-handoff",
           passed ? "true" : "false", cpu->pc, (unsigned long long)machine.native_dispatches,
           (unsigned long long)machine.clock.absolute_cycles,(unsigned long long)machine.fallback.instructions,
           (unsigned long long)machine.native_misses,(unsigned long long)machine.interpreted.count,
           (unsigned long long)machine.unsupported_instructions, (unsigned long long)machine.unsupported_io,
           (unsigned long long)stats.dma_bytes, machine.bs1_transferred ? "true" : "false", machine.bs1_crc);
    fflush(stdout);
    const GcnNativeModuleStats module_stats=gcn_native_module_stats(machine.module);
    fprintf(stderr,"[system-module] native-turns=%llu verifications=%llu rejections=%llu boundary-skips=%llu direct=%u gather-word=%u gather-bytes=%u\n",
        (unsigned long long)module_stats.calls,(unsigned long long)module_stats.verifications,(unsigned long long)module_stats.rejections,
        (unsigned long long)module_stats.boundary_skips,module_stats.direct,module_stats.gather_words,module_stats.gather_bytes);
#ifdef GCNLLR_NATIVE_APPLOADER
    u32 image_count;const GcnNativeImage* apps=gcn_native_apploader_images(&image_count);
    for(u32 i=0;i<image_count;i++)fprintf(stderr,"[system-apploader] start=%08X size=%u native-calls=%llu verifications=%llu rejections=%llu\n",
        apps[i].start,apps[i].size,(unsigned long long)apps[i].calls,
        (unsigned long long)apps[i].verifications,(unsigned long long)apps[i].rejections);
#endif
    GcnNativeAudioStats audio_stats=gcn_native_audio_stats(machine.native_audio);
    u64 ppc_native=machine.ppc_native_instructions;
#if GCNLLR_GPU_RESOURCE_EPOCHS
    const char* identity="epochs";
#elif GCNLLR_GPU_VISIBLE_CACHE
    const char* identity="visible";
#elif GCNLLR_MEMORY_WATCH
    const char* identity="watch";
#else
    const char* identity="hash";
#endif
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
    fprintf(stderr,"[system-path] scalar=inline resource-identity=%s gather=%s\n",identity,
            machine.function_cpu.gather.observe ? "direct" : "callback");
#else
    fprintf(stderr,"[system-path] scalar=host resource-identity=%s gather=callback\n",identity);
#endif
#if !GCNLLR_NATIVE_INSTRUCTION_STATE
    /* Bodies without per-instruction state count no native instructions, so
     * no instruction share exists. Report what this build does count. */
    fprintf(stderr,"[native-share] processor=GameCube-PowerPC native=not-collected interpreted_instructions=%llu "
                   "native_dispatches=%llu interpreted_addresses=%llu native_misses=%llu "
                   "basis=native-instructions-not-collected\n",
            (unsigned long long)machine.fallback.instructions,(unsigned long long)machine.native_dispatches,
            (unsigned long long)machine.interpreted.count,(unsigned long long)machine.native_misses);
#else
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
    ppc_native+=machine.function_cpu.instructions;
#endif
    gcn_native_share_report("GameCube-PowerPC",ppc_native,machine.fallback.instructions,0);
#endif
    gcn_native_share_report("GameCube-sound-DSP",audio_stats.dsp.native_instructions,
        audio_stats.dsp.interpreter_instructions,audio_stats.dsp.provider==1);
    fprintf(stderr,"[system-dsp-requests] unsupported-hle-tasks=%llu action=stopped original-hle-handover=not-linked\n",
        (unsigned long long)gcn_dsp_engine_unsupported_hle_tasks());
    fprintf(stderr,"[system-native-audio] provider=%u failed=%u updates=%llu dsp-cycles=%llu native=%llu interpreter=%llu misses=%llu bindings=%llu pc=%04X pcm-frames=%llu mail-reads=%llu mail-writes=%llu aram-transfers=%llu\n",
        audio_stats.dsp.provider,audio_stats.failed,(unsigned long long)audio_stats.engine_updates,
        (unsigned long long)audio_stats.dsp_cycle_budget,(unsigned long long)audio_stats.dsp.native_instructions,
        (unsigned long long)audio_stats.dsp.interpreter_instructions,(unsigned long long)audio_stats.dsp.misses,
        (unsigned long long)audio_stats.dsp.bindings,audio_stats.dsp.pc,(unsigned long long)audio_stats.pcm_frames,
        (unsigned long long)audio_stats.mailbox_reads,(unsigned long long)audio_stats.mailbox_writes,
        (unsigned long long)audio_stats.aram_transfers);
#ifdef GCNLLR_NATIVE_THP_VIDEO
    gcn_thp_video_close(machine.thp_video);
#endif
    audio_stop(&machine);
    gcn_recompcore_firmware_destroy(machine.firmware);
#ifdef GCNLLR_NATIVE_AUDIO_HOST
    GcnNativeAudioHostStats host_audio=gcn_native_audio_host_stats();
    fprintf(stderr,"[system-native-audio-host] producer-frames=%llu underrun-requests=%llu missing-bytes=%llu low-queue-pushes=%llu dropped-frames=%llu stretched-pushes=%llu muted=%u\n",
        (unsigned long long)host_audio.producer_frames,(unsigned long long)host_audio.underrun_requests,
        (unsigned long long)host_audio.missing_bytes,(unsigned long long)host_audio.low_queue_pushes,
        (unsigned long long)host_audio.dropped_frames,(unsigned long long)host_audio.stretched_pushes,host_audio.muted);
    gcn_native_audio_host_stop();
#endif
    gcn_native_module_set_fast_paths(machine.module,NULL);
    gcn_native_graphics_stop(&machine.graphics);
    write_session_records(&machine);
    if(machine.graphics.failed)machine.failed=true;
    gcn_native_peripherals_close(&machine.peripherals);
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
    function_cpu_close(&machine);
#endif
    machine_cpu_free(&machine);
    fprintf(stderr,"[system-native-stop] failed=%u\n",machine.failed);
    return gcn_session_exit_code(!machine.failed && (machine.quit || passed || (boot && machine.bs1_transferred)) ? 0 : 1);
}
