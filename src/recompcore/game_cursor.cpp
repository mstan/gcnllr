// SPDX-License-Identifier: MIT
#include "window.hpp"
#include <SDL3/SDL.h>
#include <imgui.h>

namespace {
SDL_Window* game_window;
bool previous_cursor_policy;

// Focus owns visibility. Relative mode still belongs to the game's input
// reader, so entering a menu never grabs the mouse or changes aiming.
bool SDLCALL focus_event(void* data, SDL_Event* event) {
    if ((event->type == SDL_EVENT_WINDOW_FOCUS_GAINED ||
         event->type == SDL_EVENT_WINDOW_FOCUS_LOST) &&
        SDL_IsMainThread() && event->window.windowID == SDL_GetWindowID(static_cast<SDL_Window*>(data))) {
        if (event->type == SDL_EVENT_WINDOW_FOCUS_GAINED)
            SDL_HideCursor();
        else
            SDL_ShowCursor();
    }
    return true;
}
}

#ifdef _WIN32
#define GCN_CURSOR_API __declspec(dllexport)
#else
#define GCN_CURSOR_API __attribute__((visibility("default")))
#endif
extern "C" GCN_CURSOR_API void gcnllr_game_cursor(int enabled) {
    if (!enabled) {
        if (!game_window) return;
        SDL_RemoveEventWatch(focus_event, game_window);
        game_window = nullptr;
        if (!previous_cursor_policy && ImGui::GetCurrentContext())
            ImGui::GetIO().ConfigFlags &= ~ImGuiConfigFlags_NoMouseCursorChange;
        SDL_ShowCursor();
        return;
    }
    SDL_Window* window = aurora::window::get_sdl_window();
    if (game_window || !window || !SDL_AddEventWatch(focus_event, window)) return;
    game_window = window;
    if (ImGui::GetCurrentContext()) {
        auto& flags = ImGui::GetIO().ConfigFlags;
        previous_cursor_policy = (flags & ImGuiConfigFlags_NoMouseCursorChange) != 0;
        flags |= ImGuiConfigFlags_NoMouseCursorChange;
    }
    if (SDL_GetKeyboardFocus() == window) SDL_HideCursor();
}
