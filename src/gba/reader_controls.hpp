// SPDX-License-Identifier: MIT
#pragma once
#include "gamecube_input.hpp"

namespace gcnllr::reader {
using namespace gamecube_input;
// GBA key register order, matching the handheld field conversion in link.inc.
inline constexpr std::array<Control,10> controls{
    A, B, X, Start, DRight, DLeft, DUp, DDown, RClick, LClick
};
inline constexpr const char* labels[]={
    "A", "B", "Select", "Start", "Right", "Left", "Up", "Down", "R", "L"
};
static_assert(std::size(labels)==controls.size());

inline Port defaults() {
    Port result{};
    result.sources=RI_SOURCE_KEYBOARD;
    result.deadzone_raw=digital_threshold;
    constexpr SDL_Scancode keys[]={SDL_SCANCODE_Z,SDL_SCANCODE_X,SDL_SCANCODE_BACKSPACE,
        SDL_SCANCODE_RETURN,SDL_SCANCODE_RIGHT,SDL_SCANCODE_LEFT,SDL_SCANCODE_UP,
        SDL_SCANCODE_DOWN,SDL_SCANCODE_S,SDL_SCANCODE_A};
    for (size_t i=0;i<controls.size();++i) {
        result.key_binding[controls[i]]=uint16_t(keys[i]);
        result.pad_binding[controls[i]]=gamepad_defaults[controls[i]];
    }
    result.pad_binding[X]=RI_BUTTON(SDL_GAMEPAD_BUTTON_BACK);
    result.pad_binding[LClick]=RI_BUTTON(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER);
    result.pad_binding[RClick]=RI_BUTTON(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER);
    return result;
}
}
