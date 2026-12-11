/* SPDX-License-Identifier: MIT */
#include "gcnllr/native_ui_view.h"
#include <stdbool.h>
#include <stdlib.h>

/* The host view that reaches guest state through title framing hooks. The
 * machine samples it once per field (at the field edge, beside pad input)
 * and every guest-visible use in that field reads the latched value, so a
 * session replay can force the recorded value; see machine_session.inc. */
static struct { bool latched; uint32_t mode,width,height; } view;

void gcn_ui_view_sample(uint32_t* mode,uint32_t* width,uint32_t* height) {
    *mode=GCN_UI_VIEW_UNMODIFIED;*width=*height=0;
#if defined(GCNLLR_NATIVE_RENDERER) && !defined(GCNLLR_SOFTWARE_GRAPHICS)
    /* Off uses the unmodified title framing, regardless of window shape. */
    if(!getenv("GCNLLR_DISPLAY_FILL_WINDOW") && !getenv("GCNLLR_DISPLAY_PIXEL_ASPECT"))return;
    extern int gcnllr_native_gx_output_size(uint32_t*,uint32_t*);
    if(!gcnllr_native_gx_output_size(width,height) || !*width || !*height) {
        *mode=GCN_UI_VIEW_UNAVAILABLE;*width=*height=0;
        return;
    }
    *mode=GCN_UI_VIEW_OUTPUT;
#endif
}

void gcn_ui_view_latch(uint32_t mode,uint32_t width,uint32_t height) {
    view.latched=true;view.mode=mode;view.width=width;view.height=height;
}

float dr_native_ui_view_pixel_aspect(uint32_t scanout_width,uint32_t scanout_height) {
    if(!scanout_width || !scanout_height)return 0.f;
    uint32_t mode=view.mode,width=view.width,height=view.height;
    if(!view.latched)gcn_ui_view_sample(&mode,&width,&height);
    if(mode==GCN_UI_VIEW_UNAVAILABLE || (mode==GCN_UI_VIEW_OUTPUT && (!width || !height)))return 0.f;
    if(mode!=GCN_UI_VIEW_OUTPUT)return 1.f;
    return ((float)width*scanout_height)/((float)height*scanout_width);
}
