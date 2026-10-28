// SPDX-License-Identifier: GPL-3.0-or-later
// Adapted from pinned RecompCore GXRuntime/src/guest_memory_dirty.c. Preserve
// separate GPU-visible flush/write generations, with atomic publication for
// concurrent native CPU/device producers and the FIFO translation consumer.
#include "gxruntime/guest_memory_dirty.h"
#include <stdatomic.h>
#include <stdint.h>
#define TRACKED_SIZE 0x02000000u
#define PAGE_SHIFT 12u
#define PAGE_COUNT (TRACKED_SIZE>>PAGE_SHIFT)
static _Atomic uint64_t page_epochs[PAGE_COUNT],write_epochs[PAGE_COUNT],next_epoch;
static atomic_bool exhausted;
#ifndef GCNLLR_OWNER_MEMORY_PUBLISHER
#define GCNLLR_OWNER_MEMORY_PUBLISHER 0
#endif
#if GCNLLR_OWNER_MEMORY_PUBLISHER != 0 && GCNLLR_OWNER_MEMORY_PUBLISHER != 1
#error GCNLLR_OWNER_MEMORY_PUBLISHER must be 0 or 1
#endif
/* Native machine ownership: CPU/cache flush, synchronous DSP and GPU effects
 * marshalled to the machine thread are the only publishers. Readers may be
 * concurrent. Keep atomic page values, but one writer needs no locked RMW or
 * compare/exchange to allocate/publish its monotonically increasing epoch.
 * The separately built multi-writer provider retains the original algorithm. */
#if GCNLLR_OWNER_MEMORY_PUBLISHER
static uint64_t owner_next_epoch;
#endif
static bool physical_range(u32 address,u32 size,u32* first,u32* last) {
    const u32 p=address&0x3FFFFFFFu;
    if(!size || p>=TRACKED_SIZE || size>TRACKED_SIZE-p)return false;
    *first=p>>PAGE_SHIFT;*last=(p+size-1u)>>PAGE_SHIFT;return true;
}
void dol_guest_memory_dirty_reset(void) {
    // Lifecycle boundary: all producers and the translator are stopped.
    for(u32 p=0;p<PAGE_COUNT;p++){atomic_store(&page_epochs[p],0);atomic_store(&write_epochs[p],0);}
    atomic_store(&next_epoch,0);atomic_store(&exhausted,false);
#if GCNLLR_OWNER_MEMORY_PUBLISHER
    owner_next_epoch=0;
#endif
}
static void publish(_Atomic uint64_t* destination,uint64_t value) {
#if GCNLLR_OWNER_MEMORY_PUBLISHER
    atomic_store_explicit(destination,value,memory_order_release);
#else
    uint64_t prior=atomic_load_explicit(destination,memory_order_relaxed);
    // An older producer may finish after a newer producer of the same page.
    while(prior<value && !atomic_compare_exchange_weak_explicit(destination,&prior,value,
          memory_order_release,memory_order_relaxed)) {}
#endif
}
static void mark(u32 address,u32 size,bool write) {
    u32 first,last;if(!physical_range(address,size,&first,&last))return;
    const uint64_t epoch=
#if GCNLLR_OWNER_MEMORY_PUBLISHER
        ++owner_next_epoch;
#else
        atomic_fetch_add_explicit(&next_epoch,1,memory_order_relaxed)+1;
#endif
    if(!epoch){atomic_store(&exhausted,true);return;}
    for(u32 p=first;p<=last;p++) {
        publish(page_epochs+p,epoch);
        if(write)publish(write_epochs+p,epoch);
    }
}
void dol_guest_memory_dirty_mark(u32 address,u32 size){mark(address,size,true);}
void dol_guest_memory_flush_mark(u32 address,u32 size){mark(address,size,false);}
static bool newest(const _Atomic uint64_t* epochs,u32 address,u32 size,u64* epoch) {
    u32 first,last;
    if(!epoch || atomic_load(&exhausted) || !physical_range(address,size,&first,&last))return false;
    uint64_t latest=0;
    for(u32 p=first;p<=last;p++) {
        const uint64_t value=atomic_load_explicit(epochs+p,memory_order_acquire);
        if(value>latest)latest=value;
    }
    *epoch=latest;return true;
}
bool dol_guest_memory_dirty_epoch(u32 a,u32 n,u64* e){return newest(page_epochs,a,n,e);}
bool dol_guest_memory_write_epoch(u32 a,u32 n,u64* e){return newest(write_epochs,a,n,e);}
