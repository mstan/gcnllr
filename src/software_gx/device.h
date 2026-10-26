/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_SOFTWARE_GX_DEVICE_H
#define GCNLLR_SOFTWARE_GX_DEVICE_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
typedef float f32; typedef double f64;
/* Compile-only raster context, never a CPU execution state or public ABI. */
typedef struct {u8* ram;u32 ram_size,pc;} CPUState;
void swgx_fail(const char* reason);
int swgx_failed(void);
int swgx_write(u32 address,const u8* bytes,u32 size,u32 flags,u32 width,u32 height,u32 stride);
u32 swgx_color(u32 x,u32 y);
u32 swgx_depth(u32 x,u32 y);
static inline u64 swgx_clock(void) {return 0;}
#define __rdtsc swgx_clock
#endif
