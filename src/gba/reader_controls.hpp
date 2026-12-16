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
    Port result;
    result.device="keyboard";
    result.keyboard={};
    result.gamepad={};
    constexpr SDL_Scancode keys[]={SDL_SCANCODE_Z,SDL_SCANCODE_X,SDL_SCANCODE_BACKSPACE,
        SDL_SCANCODE_RETURN,SDL_SCANCODE_RIGHT,SDL_SCANCODE_LEFT,SDL_SCANCODE_UP,
        SDL_SCANCODE_DOWN,SDL_SCANCODE_S,SDL_SCANCODE_A};
    const auto pad=gamepad_defaults();
    for (size_t i=0;i<controls.size();++i) {
        result.keyboard[controls[i]]={Kind::Key,keys[i]};
        result.gamepad[controls[i]]=pad[controls[i]];
    }
    result.gamepad[X]={Kind::Button,SDL_GAMEPAD_BUTTON_BACK};
    result.gamepad[LClick]={Kind::Button,SDL_GAMEPAD_BUTTON_LEFT_SHOULDER};
    result.gamepad[RClick]={Kind::Button,SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER};
    return result;
}
}
