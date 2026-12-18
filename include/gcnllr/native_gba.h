/* SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include <stdbool.h>
typedef struct DrNativeCpu DrNativeCpu;
#ifdef __cplusplus
extern "C" {
#endif
/* Set one configured cartridge's power at a title link prompt, zero-based. */
void dr_native_gba_power(DrNativeCpu*,uint32_t port,bool on);
#ifdef __cplusplus
}
#endif
