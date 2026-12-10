/* SPDX-License-Identifier: MIT */
#include "gcnllr/native_ui_view.h"
#include <stdlib.h>

float dr_native_ui_view_pixel_aspect(uint32_t scanout_width,uint32_t scanout_height) {
    if(!scanout_width || !scanout_height)return 0.f;
#if defined(GCNLLR_NATIVE_RENDERER) && !defined(GCNLLR_SOFTWARE_GRAPHICS)
    /* Off uses the unmodified title framing, regardless of window shape. */
    if(!getenv("GCNLLR_DISPLAY_FILL_WINDOW") && !getenv("GCNLLR_DISPLAY_PIXEL_ASPECT"))return 1.f;
    extern int gcnllr_native_gx_output_size(uint32_t*,uint32_t*);
    uint32_t width,height;
    if(!gcnllr_native_gx_output_size(&width,&height) || !width || !height)return 0.f;
    return ((float)width*scanout_height)/((float)height*scanout_width);
#else
    return 1.f;
#endif
}
