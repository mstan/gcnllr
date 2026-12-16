/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_RECOMPCORE_DEBUG_H
#define GCNLLR_RECOMPCORE_DEBUG_H
#include "core/cpu.h"
#include "gcnllr/display.h"
#include "gcnllr/native_audio_host.h"
#include "gcnllr/native_gx.h"
#include "gcnllr/recompcore_frame_cost.h"
#include "gcnllr/recompcore_dev_rings.h"
#include "gcnllr/recompcore_link_events.h"
#ifdef __cplusplus
extern "C" {
#endif
typedef struct GcnNativeDebug GcnNativeDebug;
typedef struct GcnNativeDebugState {
    u64 dispatches,cycles,fields,misses,unsupported_instructions,unsupported_io;
    u64 cpu_interpreter_instructions,cpu_native_instructions,native_entries;
    u64 xfb_generation,presents,draws,dsp_updates,pcm_frames;
    u64 resident_copies,resident_materializations,resident_scanouts;
    u64 resident_textures,resident_texture_hits,resident_texture_materializations,resident_texture_incompatible;
    u64 audio_cpu_cycles,dsp_cycle_budget,dsp_native_instructions,dsp_interpreter_instructions;
    u64 dsp_misses,dsp_bindings,dsp_mailbox_reads,dsp_mailbox_writes,aram_transfers;
    u32 failed,dsp_provider,dsp_failed,dsp_pc; /* 1 HLE, 2 strict AOT, 3 development interpreter */
    /* 0 when native bodies keep no per-instruction count (native_instruction_state off). */
    u32 cpu_native_instructions_collected;
    u32 pi_cause,pi_mask,dsp_control,dsp_mail_to_high,dsp_mail_from_high;
    u32 cp_status,cp_control,cp_distance,pe_control,pe_finish,vi_di0;
    u64 vi_interrupts,external_interrupts;
    u64 native_resume[GCN_RESUME_EVENT_COUNT];
    u64 native_sdk_calls[5];
    u32 rollback_tick,rollback_confirmed,rollback_desyncs;
    u64 rollback_loads,rollback_replay_ticks;
    bool rollback_active,rollback_held;
    u64 disc_reads,last_disc_offset;
    u32 last_disc_size;
    u64 pe_finish_signals,pe_finish_interrupts;
    u32 last_interrupt,vi_halfline;
    u16 vi_registers[64];
    GcnNativeAudioHostStats audio;
    u32 connected_controllers, overridden_controllers;
    u32 handheld_count;
    struct {
        u32 port;
        u64 frames, transfers;
        u32 phase, received, pc, buttons, command, failures;
    } handheld[4];
} GcnNativeDebugState;
typedef struct GcnNativeDebugConfig {
    CPUState* cpu;
    void* user;
    void (*state)(void*,GcnNativeDebugState*);
    void (*input)(void*,const GcnllrPad*,bool enabled);
    bool (*disc)(void*,const char* path); /* NULL ejects */
    bool (*xfb)(void*,u32* address,u32* width,u32* height,u32* stride);
    bool (*controller)(void*,u32 port,const GcnllrPad* pad,bool connected); /* NULL restores host input */
    bool (*write_ram)(void*,u32 offset,const u8* data,u32 size);
    bool (*resize_window)(void*,u32 width,u32 height);
    const GcnFrameCostRing* frame_cost;
    bool replay_ticks;
    bool (*request_present)(void);
    bool (*take_present)(const u8** rgba,u32* width,u32* height);
    bool (*fullscreen)(bool enabled);
    bool (*state_file)(void*,const char* path,bool load);
    bool (*rollback_hold)(void*,u32 tick);
    bool (*keyboard_mouse)(void*,u32 port,const GcnllrKeyboardMouseInput* input);
    const GcnDevRings* dev_rings;
    /* Always-on Joy Bus record; NULL without handheld ports. */
    const GcnLinkEvents* link_events;
    bool (*reader_card)(void*,const char* path);
    int (*reader)(void*,unsigned action,u8* pixels);
    bool (*snapshot)(void*,u32 slot,bool load,bool release);
} GcnNativeDebugConfig;
GcnNativeDebug* gcn_native_debug_start(const GcnNativeDebugConfig*,u16 port);
u16 gcn_native_debug_port(const GcnNativeDebug*);
void gcn_native_debug_pump(GcnNativeDebug*);
bool gcn_native_debug_quit(const GcnNativeDebug*);
bool gcn_native_debug_paused(const GcnNativeDebug*);
void gcn_native_debug_set_paused(GcnNativeDebug*,bool paused);
void gcn_native_debug_replay_tick(GcnNativeDebug*);
void gcn_native_debug_idle(void);
void gcn_native_debug_stop(GcnNativeDebug*);
#ifdef __cplusplus
}
#endif
#endif
