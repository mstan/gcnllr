/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_SOFTWARE_GX_SDL_DISPLAY_H
#define GCNLLR_SOFTWARE_GX_SDL_DISPLAY_H
#include "gcnllr/display.h"
#if defined(_WIN32) && defined(GCNLLR_SDL_DISPLAY_BUILD)
#define SWDISPLAY_API __declspec(dllexport)
#elif defined(__GNUC__)
#define SWDISPLAY_API __attribute__((visibility("default")))
#else
#define SWDISPLAY_API
#endif
#ifdef __cplusplus
extern "C" {
#endif
/* All operations belong to the thread which starts the display. Stop before
 * unloading. Hidden displays ignore physical input and perform diagnostic
 * SDL render readback; visible displays report readback_ready == 0. */
SWDISPLAY_API const GcnllrDisplayApi* gcnllr_display_get_api(uint32_t abi);
SWDISPLAY_API const char* gcnllr_sdl_display_identity_v1(void);
#ifdef __cplusplus
}
#endif
#endif
