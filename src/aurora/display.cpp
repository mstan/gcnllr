// SPDX-License-Identifier: MIT
#include "gcnllr/display.h"
#include "pixels.hpp"
#include "gamecube_input.hpp"
#include <aurora/aurora.h>
#include <aurora/event.h>
#include <dolphin/gx.h>
#include <dolphin/vi.h>
#include <SDL3/SDL.h>
#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace {
std::mutex lock;
std::condition_variable changed;
std::thread worker;
GcnllrDisplayStatus state{};
std::vector<std::uint8_t> frame;
std::uint32_t width{}, height{};
bool stopping{}, ready{}, pending{};
std::string title, data_dir, cache_dir;
bool hidden{};
// Port 1 of the shared GameCube controller policy (recomp-input-core).
gcnllr::gamecube_input::ControllerPorts pads;

void log_message(AuroraLogLevel level, const char* module, const char* message, unsigned length) {
    std::fprintf(stderr, "[aurora:%s] %.*s\n", module, int(length), message);
    if (level == LOG_FATAL) {
        std::lock_guard guard(lock);
        state.failed = state.quit = 1;
    }
}

void draw(const std::vector<std::uint8_t>& texture, std::uint32_t w, std::uint32_t h) {
    GXSetViewport(0, 0, float(w), float(h), 0, 1);
    GXSetScissor(0, 0, w, h);
    const float projection[7] = {1, 1, 0, 1, 0, 1, 0};
    GXSetProjectionv(projection);
    const float identity[3][4] = {{1,0,0,0},{0,1,0,0},{0,0,1,0}};
    GXLoadPosMtxImm(identity, GX_PNMTX0);
    GXSetCurrentMtx(GX_PNMTX0);
    GXClearVtxDesc();
    GXSetVtxDesc(GX_VA_POS, GX_DIRECT);
    GXSetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
    GXSetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);
    GXSetNumChans(0);
    GXSetNumTexGens(1);
    GXSetTexCoordGen2(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY, GX_FALSE, GX_PTIDENTITY);
    GXSetNumTevStages(1);
    GXSetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR_NULL);
    GXSetTevOp(GX_TEVSTAGE0, GX_REPLACE);
    GXSetCullMode(GX_CULL_NONE);
    GXSetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
    GXSetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_COPY);
    GXSetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
    GXSetColorUpdate(GX_TRUE);
    GXSetAlphaUpdate(GX_TRUE);
    GXTexObj object{};
    GXInitTexObj(&object, texture.data(), w, h, GX_TF_RGBA8, GX_CLAMP, GX_CLAMP, GX_FALSE);
    GXInitTexObjFilter(&object, GX_NEAR, GX_NEAR);
    GXLoadTexObj(&object, GX_TEXMAP0);
    GXBegin(GX_QUADS, GX_VTXFMT0, 4);
    GXPosition3f32(-1, 1, 0); GXTexCoord2f32(0, 0);
    GXPosition3f32(1, 1, 0); GXTexCoord2f32(1, 0);
    GXPosition3f32(1, -1, 0); GXTexCoord2f32(1, 1);
    GXPosition3f32(-1, -1, 0); GXTexCoord2f32(0, 1);
    GXEnd();
}

void thread_main() {
    try {
        // This worker owns every SDL/window/GPU operation. Explicitly establish
        // it as SDL's main thread before initialization, even when the DLL was
        // loaded from a CPU/Python thread which will wait for startup.
        SDL_SetMainReady();
        SDL_SetHint("GCNLLR_RENDER_HIDDEN", hidden ? "1" : "0");
        AuroraConfig config{};
        config.appName = title.c_str();
        config.userPath = data_dir.c_str();
        config.cachePath = cache_dir.c_str();
        config.windowWidth = 800;
        config.windowHeight = 600;
        config.pauseOnFocusLost = false;
        config.allowJoystickBackgroundEvents = true;
        config.desiredBackend = GCNLLR_AURORA_BACKEND;
        config.vsync = true;
        config.logLevel = LOG_INFO;
        config.logCallback = log_message;
        auto info = aurora_initialize(0, nullptr, &config);
        if (!info.window) throw std::runtime_error("Aurora did not create a render window");
        if (hidden) SDL_HideWindow(info.window);
        if (!hidden) {
            const char* profile = std::getenv("GCNLLR_CONTROLLER_PROFILE");
            if (!(profile && *profile ? pads.start(profile) : pads.start_default()))
                throw std::runtime_error("Unable to load the GameCube controller profile");
        }
        // Establish SDK shadow-register defaults before emitting any GX calls.
        // Aurora owns its native FIFO; this is host setup, not guest GXInit.
        GXInit(nullptr, 0);
        GXSetDither(GX_FALSE);
        AuroraSetDrawsBlocking(true);
        const auto readback = AuroraReadbackCreateStream();
        std::fprintf(stderr, "gcnllr Aurora: initialized, awaiting real VI fields\n");
        {
            std::lock_guard guard(lock);
            ready = true;
            changed.notify_all();
        }
        std::vector<std::uint8_t> pixels;
        while (true) {
            const auto* event = aurora_update();
            bool quit = false;
            while (event && event->type != AURORA_NONE) {
                if (event->type == AURORA_EXIT) quit = true;
                ++event;
            }
            GcnllrPad pad{};
            pad.stick_x = pad.stick_y = pad.substick_x = pad.substick_y = 128;
            if (pads.active()) {
                const bool focused = SDL_GetKeyboardFocus() == info.window;
                pads.poll(focused ? SDL_GetKeyboardState(nullptr) : nullptr);
                pad = pads.input().ports[0];
            }
            std::uint32_t samples[3]{};
            AuroraReadbackDest destinations[3] = {
                {0, &samples[0], sizeof(std::uint32_t), GX_FALSE},
                {1, &samples[1], sizeof(std::uint32_t), GX_FALSE},
                {2, &samples[2], sizeof(std::uint32_t), GX_FALSE}};
            if (AuroraReadbackGet(readback, destinations, 3) &&
                destinations[0].found && destinations[1].found && destinations[2].found) {
                std::lock_guard guard(lock);
                std::memcpy(state.sample_argb, samples, sizeof(samples));
                state.readback_ready = 1;
            }
            std::uint32_t w{}, h{};
            {
                std::unique_lock guard(lock);
                if (quit) state.quit = 1;
                if (stopping || state.quit || state.failed) break;
                state.pad = pad;
                if (!pending) {
                    changed.wait_for(guard, std::chrono::milliseconds(5));
                    continue;
                }
                pixels.swap(frame);
                w = width; h = height;
                pending = false;
            }
            static std::uint32_t configured_w{}, configured_h{};
            if (w != configured_w || h != configured_h) {
                GXRenderModeObj mode{};
                mode.viTVmode = VI_TVMODE_NTSC_PROG;
                mode.fbWidth = mode.viWidth = std::uint16_t(w);
                mode.efbHeight = mode.xfbHeight = mode.viHeight = std::uint16_t(h);
                VIConfigure(&mode);
                configured_w = w; configured_h = h;
            }
            if (!aurora_begin_frame()) continue;
            draw(pixels, w, h);
            const AuroraReadbackPeekRequest points[] = {
                {0, AURORA_READBACK_PEEK_ARGB, std::uint16_t(w/8), std::uint16_t(h/2)},
                {1, AURORA_READBACK_PEEK_ARGB, std::uint16_t(w/2), std::uint16_t(h/2)},
                {2, AURORA_READBACK_PEEK_ARGB, std::uint16_t(w*7/8), std::uint16_t(h/2)}};
            if (!AuroraReadbackCapturePeeks(readback, points, 3))
                throw std::runtime_error("Aurora rejected actual GPU readback");
            aurora_end_frame();
            std::lock_guard guard(lock);
            ++state.presented;
        }
        AuroraReadbackDestroyStream(readback);
        pads.stop();
        aurora_shutdown();
    } catch (const std::exception& error) {
        pads.stop();
        std::fprintf(stderr, "gcnllr Aurora failed: %s\n", error.what());
        std::lock_guard guard(lock);
        state.failed = state.quit = 1;
        ready = true;
        changed.notify_all();
    }
}

int start(const GcnllrDisplayConfig* config) {
    if (!config || config->abi != GCNLLR_DISPLAY_ABI || !config->data_directory || !config->cache_directory)
        return 0;
    std::unique_lock guard(lock);
    if (worker.joinable()) return 0;
    title = config->title ? config->title : "Nintendo GameCube";
    data_dir = config->data_directory;
    cache_dir = config->cache_directory;
    hidden = config->hidden != 0;
    state = {};
    state.pad.stick_x = state.pad.stick_y = 128;
    state.pad.substick_x = state.pad.substick_y = 128;
    stopping = ready = pending = false;
    worker = std::thread(thread_main);
    changed.wait(guard, [] { return ready; });
    return !state.failed;
}
int publish(const std::uint8_t* bytes, std::uint32_t w, std::uint32_t h, std::uint32_t stride) {
    try {
        auto pixels = gcnllr::tile_xfb(bytes, w, h, stride);
        std::lock_guard guard(lock);
        if (!ready || state.quit || state.failed) return 0;
        ++state.published;
        if (pending) ++state.coalesced;
        frame.swap(pixels);
        width = w; height = h; pending = true;
        changed.notify_all();
        return 1;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "gcnllr Aurora rejected field: %s\n", error.what());
        return 0;
    }
}
void status(GcnllrDisplayStatus* out) {
    if (!out) return;
    std::lock_guard guard(lock);
    *out = state;
}
void stop() {
    {
        std::lock_guard guard(lock);
        stopping = true;
        changed.notify_all();
    }
    if (worker.joinable()) worker.join();
}
const GcnllrDisplayApi api{GCNLLR_DISPLAY_ABI, start, publish, status, stop};
}

#ifdef _WIN32
#define GCNLLR_EXPORT __declspec(dllexport)
#else
#define GCNLLR_EXPORT __attribute__((visibility("default")))
#endif
extern "C" GCNLLR_EXPORT const GcnllrDisplayApi* gcnllr_display_get_api(std::uint32_t abi) {
    return abi == GCNLLR_DISPLAY_ABI ? &api : nullptr;
}
