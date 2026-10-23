/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_NATIVE_GX_H
#define GCNLLR_NATIVE_GX_H
#include "display.h"
#ifdef __cplusplus
extern "C" {
#endif
#define GCNLLR_NATIVE_GX_ABI 3u
typedef struct {
    uint32_t abi;
    const char* title;
    const char* data_directory;
    const char* cache_directory;
    uint32_t hidden;
    uint8_t* mem1;
    uint32_t mem1_size;
    void* user;
    /* Invoked synchronously on the calling machine thread. The memory and
     * device owner remains the machine; no foreign CPU state crosses the ABI. */
    void (*bp_write)(void* user, uint32_t reg, uint32_t value);
    int (*write_copy)(void* user, uint32_t address, const uint8_t* bytes, uint32_t size,
                      uint32_t display, uint32_t width, uint32_t height, uint32_t stride);
    /* No CPU/DMA writes run concurrently with a service entry. Reports all
     * writes, including raw compiled stores. Zero means hash actual bytes. */
    int (*memory_epoch)(void* user,uint32_t address,uint32_t size,uint64_t* epoch);
} GcnllrNativeGxConfig;
typedef struct {
    uint64_t fifo_bytes, draws, display_copies, texture_copies, readback_ns;
    uint32_t failed, quit;
    GcnllrPad pad;
    uint64_t presents;
    uint64_t texture_generation_hits,texture_hashes,epoch_queries,epoch_cached;
} GcnllrNativeGxStatus;
typedef struct {
    uint32_t abi;
    int (*start)(const GcnllrNativeGxConfig*);
    int (*fifo)(const uint8_t*, uint32_t);
    int (*drain)(void);
    void (*status)(GcnllrNativeGxStatus*);
    int (*peek)(uint32_t depth, uint16_t x, uint16_t y, uint32_t* value);
    void (*stop)(void);
    int (*present)(const uint8_t* yuy2, uint32_t width, uint32_t height, uint32_t stride);
} GcnllrNativeGxApi;
typedef const GcnllrNativeGxApi* (*GcnllrNativeGxGetApi)(uint32_t abi);
#ifdef __cplusplus
}
#endif
#endif
