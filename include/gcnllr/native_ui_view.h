/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_NATIVE_UI_VIEW_H
#define GCNLLR_NATIVE_UI_VIEW_H
#include <stdint.h>
typedef struct DrNativeCpu DrNativeCpu;
#ifdef __cplusplus
extern "C" {
#endif
/* Keep UI proportions at a display pixel-aspect ratio; anchor -1/0/1 is
 * left/center/right in the whole EFB. Scissors follow the same transform.
 * Every returned token must be ended, including identity UINT32_MAX. */
uint32_t dr_native_ui_view_begin(DrNativeCpu*,float pixel_aspect,float anchor);
void dr_native_ui_view_end(DrNativeCpu*,uint32_t token);
#ifdef __cplusplus
}
#endif
#endif
