/* SPDX-License-Identifier: MIT */
#include "gcnllr/gx_fifo_owner.h"
#include <assert.h>
#include <stdlib.h>
#include <string.h>

enum { PAGE_SHIFT=12 };

void gcn_gx_fifo_owner_release(GcnGxFifoOwner* fifo) {
    free(fifo->storage);free(fifo->locations);free(fifo->slots);free(fifo->page_counts);
    *fifo=(GcnGxFifoOwner){0};
}
bool gcn_gx_fifo_owner_clone(GcnGxFifoOwner* out,const GcnGxFifoOwner* from) {
    if(!out || !from || out->storage)return false;
    if(!from->storage){*out=*from;return true;}
    const uint32_t pages=((from->start+from->size-1u)>>PAGE_SHIFT)-(from->start>>PAGE_SHIFT)+1u;
    GcnGxFifoOwner copy=*from;
    copy.storage=malloc(copy.capacity);
    copy.locations=malloc((size_t)(copy.size/GCN_GX_FIFO_BLOCK)*sizeof(*copy.locations));
    copy.slots=malloc((size_t)(copy.capacity/GCN_GX_FIFO_BLOCK)*sizeof(*copy.slots));
    copy.page_counts=malloc(pages);
    if(!copy.storage || !copy.locations || !copy.slots || !copy.page_counts) {
        gcn_gx_fifo_owner_release(&copy);return false;
    }
    memcpy(copy.storage,from->storage,copy.capacity);
    memcpy(copy.locations,from->locations,(size_t)(copy.size/GCN_GX_FIFO_BLOCK)*sizeof(*copy.locations));
    memcpy(copy.slots,from->slots,(size_t)(copy.capacity/GCN_GX_FIFO_BLOCK)*sizeof(*copy.slots));
    memcpy(copy.page_counts,from->page_counts,pages);*out=copy;return true;
}
void gcn_gx_fifo_owner_restore_flags(const GcnGxFifoOwner* fifo,uint8_t* flags) {
    if(!fifo->storage)return;
    const uint32_t first=fifo->start>>PAGE_SHIFT,last=(fifo->start+fifo->size-1u)>>PAGE_SHIFT;
    for(uint32_t p=first;p<=last;++p)
        flags[p]=(uint8_t)((flags[p]&~GCN_GX_FIFO_PAGE_FLAG)|(fifo->page_counts[p-first]?GCN_GX_FIFO_PAGE_FLAG:0u));
}

bool gcn_gx_fifo_owner_open(GcnGxFifoOwner* fifo,uint32_t start,uint32_t end,uint32_t first) {
    if(fifo->storage || end>=UINT32_MAX-GCN_GX_FIFO_BLOCK*2u || start>end ||
       first<start || first>end || ((start|end|first)&(GCN_GX_FIFO_BLOCK-1u)))return false;
    const uint32_t size=end-start+GCN_GX_FIFO_BLOCK;
    const uint32_t capacity=size+GCN_GX_FIFO_BLOCK;
    uint8_t* storage=malloc(capacity);
    uint32_t* locations=calloc(size/GCN_GX_FIFO_BLOCK,sizeof(*locations));
    uint32_t* slots=calloc(capacity/GCN_GX_FIFO_BLOCK,sizeof(*slots));
    uint8_t* page_counts=calloc((end>>PAGE_SHIFT)-(start>>PAGE_SHIFT)+1u,1);
    if(!storage || !locations || !slots || !page_counts) {
        free(storage);free(locations);free(slots);free(page_counts);return false;
    }
    *fifo=(GcnGxFifoOwner){.storage=storage,.page_counts=page_counts,.locations=locations,.slots=slots,
        .start=start,.size=size,.capacity=capacity,.expected=first,
        .memory_range=((uint64_t)(end+GCN_GX_FIFO_BLOCK)<<32)|start};
    return true;
}

bool gcn_gx_fifo_owner_matches(const GcnGxFifoOwner* fifo,uint32_t start,uint32_t end) {
    return fifo->storage && fifo->start==start && fifo->size==end-start+GCN_GX_FIFO_BLOCK;
}

bool gcn_gx_fifo_owner_contiguous(const GcnGxFifoOwner* fifo) {
    return !fifo->ready_size || fifo->ready_start+fifo->ready_size==fifo->cursor;
}

uint32_t gcn_gx_fifo_owner_reserve(GcnGxFifoOwner* fifo,uint8_t* mem,uint8_t* flags,uint32_t offset) {
    assert(fifo->storage && gcn_gx_fifo_owner_contiguous(fifo));
    assert(offset>=fifo->start && offset-fifo->start<fifo->size && !(offset&(GCN_GX_FIFO_BLOCK-1u)));
    fifo->expected=offset;
    const uint32_t old=fifo->slots[fifo->cursor/GCN_GX_FIFO_BLOCK];
    if(!old || fifo->locations[old-1u]!=fifo->cursor+1u)return 0;
    /* CP can rebase a cursor within the same physical ring. Keep the ring's
     * other logical owners and retire only the one slot about to be reused. */
    return gcn_gx_fifo_owner_observe(fifo,mem,flags,
        fifo->start+(old-1u)*GCN_GX_FIFO_BLOCK,GCN_GX_FIFO_BLOCK);
}
void gcn_gx_fifo_owner_commit(GcnGxFifoOwner* fifo,uint8_t* flags,uint32_t offset,uint32_t next) {
    assert(fifo->storage && offset==fifo->expected && gcn_gx_fifo_owner_contiguous(fifo));
    const uint32_t page=offset>>PAGE_SHIFT,first_page=fifo->start>>PAGE_SHIFT;
    const uint32_t block=(offset-fifo->start)/GCN_GX_FIFO_BLOCK;
    if(!fifo->locations[block] && ++fifo->page_counts[page-first_page]==1)
        flags[page]|=GCN_GX_FIFO_PAGE_FLAG;
    if(!fifo->ready_size)fifo->ready_start=fifo->cursor;
    fifo->locations[block]=fifo->cursor+1u;
    fifo->slots[fifo->cursor/GCN_GX_FIFO_BLOCK]=block+1u;
    fifo->ready_size+=GCN_GX_FIFO_BLOCK;
    /* One extra burst keeps the previous logical bytes readable until the
     * incoming burst commits. A sequential wrap supersedes its old address
     * before reusing the physical slot. */
    fifo->cursor+=GCN_GX_FIFO_BLOCK;
    if(fifo->cursor==fifo->capacity)fifo->cursor=0;
    fifo->expected=next;
}

uint32_t gcn_gx_fifo_owner_observe(GcnGxFifoOwner* fifo,uint8_t* mem,uint8_t* flags,
                                  uint32_t offset,uint32_t size) {
    if(!fifo->storage || !size)return 0;
    const uint64_t end=(uint64_t)offset+size;
    const uint32_t ring_end=fifo->start+fifo->size;
    if(offset>=ring_end || end<=fifo->start)return 0;
    const uint32_t first=offset>fifo->start ? offset : fifo->start;
    const uint32_t last=end<ring_end ? (uint32_t)end : ring_end;
    const uint32_t first_page=fifo->start>>PAGE_SHIFT;
    uint32_t observed=0;
    for(uint32_t at=first&~(GCN_GX_FIFO_BLOCK-1u);at<last;at+=GCN_GX_FIFO_BLOCK) {
        uint32_t* location=fifo->locations+(at-fifo->start)/GCN_GX_FIFO_BLOCK;
        if(!*location)continue;
        memcpy(mem+at,fifo->storage+(*location-1u),GCN_GX_FIFO_BLOCK);
        *location=0;++observed;
        const uint32_t page=at>>PAGE_SHIFT;
        if(!--fifo->page_counts[page-first_page])flags[page]&=(uint8_t)~GCN_GX_FIFO_PAGE_FLAG;
    }
    return observed;
}

uint32_t gcn_gx_fifo_owner_close(GcnGxFifoOwner* fifo,uint8_t* mem,uint8_t* flags) {
    const uint32_t observed=gcn_gx_fifo_owner_observe(fifo,mem,flags,fifo->start,fifo->size);
    gcn_gx_fifo_owner_release(fifo);
    return observed;
}
