/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_NATIVE_ADDRESS_SPACE_H
#define GCNLLR_NATIVE_ADDRESS_SPACE_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t* base;
    uint8_t* mem1;
    uint32_t mem1_size;
} GcnNativeAddressSpace;

/* Guest code indexes base by address. Both MEM1 mirrors alias the same
 * storage and other guest addresses are inaccessible. Device, debug and
 * materialization code uses the separate mem1 view with explicit observers.
 * Platforms lacking this arrangement can use checked RAM. */
bool gcn_native_address_space_open(GcnNativeAddressSpace*, uint32_t mem1_size);
void gcn_native_address_space_close(GcnNativeAddressSpace*);

#endif
