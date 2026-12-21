/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_NATIVE_UI_VIEW_H
#define GCNLLR_NATIVE_UI_VIEW_H
#include <stdint.h>
typedef struct DrNativeCpu DrNativeCpu;
#ifdef __cplusplus
extern "C" {
#endif
/* Display width expansion relative to the title's native scanout extent.
 * Zero means the native display is not ready. Non-native graphics providers
 * return the identity ratio. This query never writes guest memory. */
float dr_native_ui_view_pixel_aspect(uint32_t scanout_width,uint32_t scanout_height);
/* Publish the grid of independent local cameras while drawing a split frame.
 * The hint expires after three video fields, including on return to menus. */
void dr_native_ui_view_layout(DrNativeCpu*,uint32_t columns,uint32_t rows,uint32_t views);
/* The next display copy contains proportional artwork in its center.
 * Extend the surrounding colors on the host display only. */
void dr_native_ui_view_artwork(float fraction);
/* Center the entire next display copy in this fraction of the host width.
 * Guest copies, clipping and geometry are unaffected. */
void dr_native_ui_view_fit(float fraction);
/* Host side: the machine samples the host output view once per field and
 * latches it; the ratio above then reads only the latched value. Unmodified
 * framing yields ratio 1, an unavailable output size ratio 0. */
enum { GCN_UI_VIEW_UNMODIFIED=0, GCN_UI_VIEW_OUTPUT=1, GCN_UI_VIEW_UNAVAILABLE=2 };
void gcn_ui_view_sample(uint32_t* mode,uint32_t* width,uint32_t* height);
void gcn_ui_view_latch(uint32_t mode,uint32_t width,uint32_t height);
/* Keep UI proportions at a display pixel-aspect ratio; anchor -1/0/1 is
 * left/center/right in the whole EFB. Scissors follow the same transform.
 * Every returned token must be ended, including identity UINT32_MAX. */
uint32_t dr_native_ui_view_begin(DrNativeCpu*,float pixel_aspect,float anchor);
void dr_native_ui_view_end(DrNativeCpu*,uint32_t token);
/* Apply a default view only to standalone draws. Nested text, sprite and
 * panel helpers inherit their parent transform. End even a no-op token. */
uint32_t dr_native_ui_view_begin_default(DrNativeCpu*,float pixel_aspect,float anchor);
/* Texture-copy source columns for a 2D effect the title draws in a widened
 * space: EFB x = ax * guest x + bx; destinations keep their size. Display
 * copies are unaffected. Every token must be ended, like UI views. */
uint32_t dr_native_copy_view_begin(DrNativeCpu*,float ax,float bx);
void dr_native_copy_view_end(DrNativeCpu*,uint32_t token);
/* Optional presentation-only handheld objects. The EWRAM bank starts
 * with a byte length and relative 16-bit offsets to packed OBJ triples. */
void dr_native_handheld_begin(DrNativeCpu*,uint32_t port);
void dr_native_handheld_object(DrNativeCpu*,uint32_t port,int x,int y,
                               uint32_t bank,uint32_t frame,uint32_t parts,uint32_t priority);
void dr_native_handheld_end(DrNativeCpu*,uint32_t port);
#ifdef __cplusplus
}
#endif
#endif
