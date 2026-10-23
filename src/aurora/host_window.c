/* SPDX-License-Identifier: MIT */
#include "host/host_window.h"
#include "si/si.h"
#include "gcnllr/display.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#ifndef GCNLLR_DISPLAY_LIBRARY
#error Aurora host builds must provide their fixed display library path
#endif
static const GcnllrDisplayApi* api;
static HMODULE display_library;
static int failed, quit;
static unsigned polls;
static GcnllrPad previous_pad = {0,128,128,128,128,0,0};

int gcn_host_window_enabled(void) {
    const char* enabled = getenv("GCN_WINDOW");
    return enabled && *enabled && *enabled != '0';
}
int gcn_present_stats_enabled(void) {
    const char* enabled = getenv("GCN_PRESENT_STATS");
    return enabled && *enabled && *enabled != '0';
}
static void stop(void) {
    if (api) api->stop();
    api = NULL;
    if (display_library) FreeLibrary(display_library);
    display_library = NULL;
}
static void poll(void) {
    if (!api) return;
    GcnllrDisplayStatus status = {0};
    api->status(&status);
    quit = status.quit;
    failed |= status.failed;
    /* Apply input from the CPU thread; renderer never writes live SI state. */
    const GcnllrPad* pad = &status.pad;
    int input_changed = pad->buttons != previous_pad.buttons ||
        pad->stick_x != previous_pad.stick_x || pad->stick_y != previous_pad.stick_y ||
        pad->substick_x != previous_pad.substick_x || pad->substick_y != previous_pad.substick_y ||
        pad->trigger_l != previous_pad.trigger_l || pad->trigger_r != previous_pad.trigger_r;
    if (input_changed) gcn_si_debug_set_input(1, status.pad.buttons,
        1, status.pad.stick_x, 1, status.pad.stick_y,
        1, status.pad.substick_x, 1, status.pad.substick_y,
        1, status.pad.trigger_l, 1, status.pad.trigger_r, 0);
    previous_pad = *pad;
}
void gcn_host_window_start(CPUState* cpu) {
    (void)cpu;
    if (!gcn_host_window_enabled() || api) return;
    char full_path[32768];
    DWORD path_size = GetFullPathNameA(GCNLLR_DISPLAY_LIBRARY, sizeof(full_path), full_path, NULL);
    display_library = path_size && path_size < sizeof(full_path)
        ? LoadLibraryExA(full_path, NULL, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS) : NULL;
    DWORD load_error = display_library ? 0 : GetLastError();
    GcnllrDisplayGetApi get_api = display_library
        ? (GcnllrDisplayGetApi)(void*)GetProcAddress(display_library, "gcnllr_display_get_api") : NULL;
    if (!get_api || !(api = get_api(GCNLLR_DISPLAY_ABI))) {
        fprintf(stderr, "gcnllr: Aurora display library missing or ABI mismatch (Win32 error %lu): %s\n",
            (unsigned long)load_error, GCNLLR_DISPLAY_LIBRARY);
        failed = 1;
        stop();
        return;
    }
    atexit(stop);
    const char* hidden = getenv("GCNLLR_BACKGROUND");
    GcnllrDisplayConfig config = {GCNLLR_DISPLAY_ABI, "Nintendo GameCube",
        getenv("GCNLLR_DISPLAY_DATA"), getenv("GCNLLR_DISPLAY_CACHE"),
        hidden && *hidden && *hidden != '0'};
    if (!api->start(&config)) {
        fprintf(stderr, "gcnllr: Aurora display initialization failed\n");
        failed = 1;
    }
}
void gcn_host_window_present(const u8* xfb, u32 width, u32 height, u32 stride) {
    if (!api || failed) return;
    if (!api->publish(xfb, width, height, stride)) {
        fprintf(stderr, "gcnllr: Aurora rejected actual VI field\n");
        failed = 1;
    }
    poll();
}
int gcn_host_window_quit_requested(void) {
    if ((++polls & 4095u) == 0) poll();
    return failed || quit;
}
int gcn_host_window_failed(void) { return failed; }
void gcn_host_window_get_stats(GcnPresentStats* out) {
    memset(out, 0, sizeof(*out));
    if (!api) return;
    GcnllrDisplayStatus status = {0};
    api->status(&status);
    out->enabled = true;
    out->posts = status.published;
    out->coalesced = status.coalesced;
    out->distinct = status.presented;
}
void gcn_host_window_print_stats(void) {
    if (!gcn_present_stats_enabled()) return;
    GcnPresentStats status;
    gcn_host_window_get_stats(&status);
    fprintf(stderr, "gcnllr Aurora display: posts=%llu presented=%llu coalesced=%llu failed=%d\n",
        (unsigned long long)status.posts, (unsigned long long)status.distinct,
        (unsigned long long)status.coalesced, failed);
}
