/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_GX_FIFO_OWNER_H
#define GCNLLR_GX_FIFO_OWNER_H
#include <stdbool.h>
#include <stdint.h>

enum { GCN_GX_FIFO_PAGE_FLAG=2u, GCN_GX_FIFO_BLOCK=32u };
typedef struct {
    uint8_t* storage;
    uint8_t* page_counts;
    uint32_t* locations;
    uint32_t* slots;
    uint32_t start,size,capacity,cursor,expected;
    uint32_t ready_start,ready_size;
    uint64_t memory_range; /* Absolute start in low half, exclusive limit in high half. */
} GcnGxFifoOwner;

bool gcn_gx_fifo_owner_open(GcnGxFifoOwner*,uint32_t start,uint32_t end,uint32_t first);
/* Clone the owned storage/indexes at a quiescent machine boundary. The
 * destination must be empty. Does not touch RAM or publish page flags. */
bool gcn_gx_fifo_owner_clone(GcnGxFifoOwner*,const GcnGxFifoOwner*);
void gcn_gx_fifo_owner_release(GcnGxFifoOwner*);
void gcn_gx_fifo_owner_restore_flags(const GcnGxFifoOwner*,uint8_t* page_flags);
uint32_t gcn_gx_fifo_owner_close(GcnGxFifoOwner*,uint8_t* memory,uint8_t* page_flags);
bool gcn_gx_fifo_owner_matches(const GcnGxFifoOwner*,uint32_t start,uint32_t end);
bool gcn_gx_fifo_owner_contiguous(const GcnGxFifoOwner*);
uint32_t gcn_gx_fifo_owner_reserve(GcnGxFifoOwner*,uint8_t* memory,uint8_t* page_flags,uint32_t offset);
void gcn_gx_fifo_owner_commit(GcnGxFifoOwner*,uint8_t* page_flags,uint32_t offset,uint32_t next);
uint32_t gcn_gx_fifo_owner_observe(GcnGxFifoOwner*,uint8_t* memory,uint8_t* page_flags,
                                  uint32_t offset,uint32_t size);
#endif
