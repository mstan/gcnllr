/* SPDX-License-Identifier: MIT */
#include "machine.h"
#include "fifo.h"
#include "gcnllr/native_gx.h"
#include "host/host_window.h"
#include "cpu/native_code.h"
#include "memory/write_epoch.h"
#include "debug/rings.h"
#include "gx/gx.h"
#include "si/si.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>
#ifndef GCNLLR_NATIVE_GX_LIBRARY
#error A fixed native GX service library is required
#endif
static CPUState* machine_cpu;
static HMODULE library;
static const GcnllrNativeGxApi* api;
static GcnllrNativeGxGameCubeInput gamecube_input;
static GcnllrGameCubeInput gamecube_previous;
static int gamecube_input_started;
static int failed,quit;
static u64 posts;
static GcnNativeFifo fifo;
static GcnllrPad previous={0,128,128,128,128,0,0};

void gcn_native_gx_machine_init(CPUState* cpu,GcnCp* cp,GcnPe* pe) {
    (void)pe;machine_cpu=cpu;
    gcn_native_fifo_init(&fifo,cpu,cp,gcn_native_gx_machine_fifo);
}
static void bp(void* user,uint32_t reg,uint32_t value) {
    (void)user;
#ifdef GCNLLR_NATIVE_GX
    gcn_gx_native_bp(reg,value);
#else
    /* Display/input still use Aurora when the cooperating LLE graphics
     * modules own FIFO/CP/XF/BP/raster/PE. No retail command reaches this DLL. */
    (void)reg;(void)value;failed=1;
#endif
}
static int memory_epoch(void* user,uint32_t address,uint32_t size,uint64_t* epoch) {
    return gcn_mem_write_epoch((CPUState*)user,address,size,epoch);
}
static int write_copy(void* user,uint32_t address,const uint8_t* bytes,uint32_t size,
                      uint32_t display,uint32_t width,uint32_t height,uint32_t stride) {
    CPUState* cpu=(CPUState*)user;
    u32 offset=address&0x1FFFFFFFu;
    if (!bytes || offset>cpu->ram_size || size>cpu->ram_size-offset) return 0;
    if (display) {
        if (!height || width>640 || width*2u>stride || (u64)height*stride!=size) return 0;
        gcn_gx_xfb_write_begin();
        for (u32 row=0;row<height;row++) {
            gcn_ring_watch_check_span(offset+row*stride,width*2u,0x47585846u);
            memcpy(cpu->ram+offset+(size_t)row*stride,bytes+(size_t)row*stride,width*2u);
            gcn_native_code_invalidate(offset+row*stride,width*2u);
        }
        gcn_ring_xfb_pub_advance();
        gcn_gx_xfb_hash_feed(cpu->ram+offset,stride,width*2u,height);
        gcn_gx_xfb_dump_feed(cpu->ram+offset,stride,width*2u,height);
        gcn_gx_xfb_write_end();
    } else {
        gcn_ring_watch_check_span(offset,size,0x47585458u);
        memcpy(cpu->ram+offset,bytes,size);
        gcn_native_code_invalidate(offset,size);
    }
    return 1;
}
void gcn_native_gx_machine_shutdown(void) {
    if (api) api->stop();
    api=NULL;
    gamecube_input=NULL;
    gamecube_input_started=0;
    if (library) FreeLibrary(library);
    library=NULL;
}
static GcnllrNativeGxStatus poll_status(void) {
    GcnllrNativeGxStatus status={0};api->status(&status);
    failed|=status.failed;quit|=status.quit;
    return status;
}
/* Input is observed where vi.c asks for window status: at the retrace
 * boundary and on the dispatch loop's periodic quit check. Presentation at
 * active video only refreshes failure/quit status. */
static void poll(void) {
    if (!api) return;
    const GcnllrNativeGxStatus status=poll_status();
    GcnllrGameCubeInput pads;
    if (gamecube_input && gamecube_input(GCNLLR_GAMECUBE_INPUT_ABI, &pads)) {
        for (u32 port = 0; port < GCN_SI_CHANNELS; ++port) {
            const u32 bit = 1u << port;
            const GcnllrPad* pad = &pads.ports[port];
            const GcnllrPad* before = &gamecube_previous.ports[port];
            if (gamecube_input_started && !((pads.connected ^ gamecube_previous.connected) & bit) &&
                pad->buttons == before->buttons &&
                pad->stick_x == before->stick_x && pad->stick_y == before->stick_y &&
                pad->substick_x == before->substick_x && pad->substick_y == before->substick_y &&
                pad->trigger_l == before->trigger_l && pad->trigger_r == before->trigger_r)
                continue;
            const GcnSiPadInput input = {(u16)pad->buttons, pad->stick_x, pad->stick_y,
                pad->substick_x, pad->substick_y, pad->trigger_l, pad->trigger_r};
            gcn_si_host_set_port(port, pads.connected & bit ? &input : NULL);
        }
        gamecube_previous = pads;
        gamecube_input_started = 1;
        return;
    }
    if (status.pad.buttons!=previous.buttons || status.pad.stick_x!=previous.stick_x ||
        status.pad.stick_y!=previous.stick_y || status.pad.substick_x!=previous.substick_x ||
        status.pad.substick_y!=previous.substick_y || status.pad.trigger_l!=previous.trigger_l ||
        status.pad.trigger_r!=previous.trigger_r) {
        gcn_si_debug_set_input(1,status.pad.buttons,1,status.pad.stick_x,1,status.pad.stick_y,
            1,status.pad.substick_x,1,status.pad.substick_y,1,status.pad.trigger_l,1,status.pad.trigger_r,0);
        previous=status.pad;
    }
}
int gcn_native_gx_machine_fifo(const u8* bytes,u32 size) {
    if (!api || !api->fifo(bytes,size)) { failed=1;return 0; }
    return 1;
}
void gcn_native_gx_machine_tick(u32 cycles) {
    if (!gcn_native_fifo_tick(&fifo,cycles)) failed=1;
}
void gcn_native_gx_machine_drain(void) {
    if (api && (!gcn_native_fifo_drain(&fifo) || !api->drain())) failed=1;
}
int gcn_native_gx_machine_peek(int depth,u16 x,u16 y,u32* value) {
    return api && api->peek(depth,x,y,value);
}
int gcn_host_window_enabled(void) { return 1; }
int gcn_present_stats_enabled(void) { return 1; }
void gcn_host_window_start(CPUState* cpu) {
    if (api) return;
    machine_cpu=cpu;
    /* LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR accepts forward slashes for the
     * target but fails to resolve its sibling dependencies on Windows.
     * Normalize the build-system path before invoking the restricted loader. */
    char full_path[32768];
    DWORD path_length=GetFullPathNameA(GCNLLR_NATIVE_GX_LIBRARY,sizeof(full_path),full_path,NULL);
    if (!path_length || path_length>=sizeof(full_path)) {
        fprintf(stderr,"gcnllr: native GX library path could not be resolved\n");failed=1;return;
    }
    library=LoadLibraryExA(full_path,NULL,
        LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    GcnllrNativeGxGetApi get=library
        ? (GcnllrNativeGxGetApi)(void*)GetProcAddress(library,"gcnllr_native_gx_get_api") : NULL;
    api=get ? get(GCNLLR_NATIVE_GX_ABI) : NULL;
    if (!api) { fprintf(stderr,"gcnllr: native GX library missing/ABI mismatch (error %lu)\n",GetLastError());failed=1;return; }
    const char* hidden=getenv("GCNLLR_BACKGROUND");
    gamecube_input=(GcnllrNativeGxGameCubeInput)(void*)GetProcAddress(library,"gcnllr_native_gx_gamecube_input");
    const char* controller_profile=getenv("GCNLLR_CONTROLLER_PROFILE");
    if (controller_profile && *controller_profile && !(hidden && *hidden && *hidden!='0') && !gamecube_input) {
        fprintf(stderr,"gcnllr: this native GX library does not support GameCube controller profiles\n");
        failed=1;gcn_native_gx_machine_shutdown();return;
    }
    const char* title=getenv("GCN_WINDOW_TITLE");
    GcnllrNativeGxConfig config={GCNLLR_NATIVE_GX_ABI,
        title && *title ? title : "Nintendo GameCube",
        getenv("GCNLLR_DISPLAY_DATA"),getenv("GCNLLR_DISPLAY_CACHE"),
        hidden && *hidden && *hidden!='0',cpu->ram,cpu->ram_size,cpu,bp,write_copy,memory_epoch};
    if (!api->start(&config)) { failed=1;gcn_native_gx_machine_shutdown();return; }
    atexit(gcn_native_gx_machine_shutdown);
}
void gcn_host_window_present(const u8* xfb,u32 width,u32 height,u32 stride) {
    ++posts;if (!api || !api->present(xfb,width,height,stride)) failed=1;
    if (api) (void)poll_status();
}
int gcn_host_window_quit_requested(void) {
    poll();
    return failed || quit;
}
int gcn_host_window_failed(void) { return failed; }
void gcn_host_window_get_stats(GcnPresentStats* out) {
    memset(out,0,sizeof(*out));if (!api) return;
    GcnllrNativeGxStatus status={0};api->status(&status);
    out->enabled=true;out->posts=posts;out->distinct=status.presents;
}
void gcn_host_window_print_stats(void) {
    if (!api) return;
    GcnllrNativeGxStatus status={0};api->status(&status);
    fprintf(stderr,"[native-gx] bytes=%llu draws=%llu display-copies=%llu texture-copies=%llu readback-ms=%.3f failed=%u\n",
        (unsigned long long)status.fifo_bytes,(unsigned long long)status.draws,
        (unsigned long long)status.display_copies,(unsigned long long)status.texture_copies,
        (double)status.readback_ns/1e6,status.failed);
}
