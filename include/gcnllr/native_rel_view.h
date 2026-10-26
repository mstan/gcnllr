/* SPDX-License-Identifier: MIT
 * Owner-thread, verified native-code view. Live guest placement and operands
 * remain owned by the actual loader; this table contains no guest RAM image.
 */
#ifndef GCNLLR_NATIVE_REL_VIEW_H
#define GCNLLR_NATIVE_REL_VIEW_H
#include "gcnllr/native_rel.h"
#include "gcnllr/memory_watch.h"
#define GCN_NATIVE_REL_VIEW_ABI 1u
#define GCN_NATIVE_REL_VIEW_MAX_SECTIONS 1024u
#define GCN_NATIVE_REL_VIEW_OWNER_WORDS 32u
typedef struct GcnNativeRelBindingView {
    u32 header,start,table,bound,dirty,metadata_valid;
    u64 metadata_generation;
} GcnNativeRelBindingView;
typedef struct GcnNativeRelView {
    u32 abi,page_count,owner_words,memory_size;
    const CPUState* cpu;
    const u8* memory;
    const GcnNativeRelCatalog* catalog;
    const GcnNativeRelBindingView* bindings;
    const u32* occupied;
    const u32* owners;
    GcnMemoryWatchClock clock;
    const bool* failed;
} GcnNativeRelView;
/* Owns a dedicated write observer. Current host texture write-watch and this
 * group cannot each own the same region; select compatible build providers.
 * Portable/no-observer builds keep the functioning checked resolver. */
#ifdef __cplusplus
extern "C" {
#endif
bool gcn_native_rel_enable_view(GcnNativeRel*);
const GcnNativeRelView* gcn_native_rel_view(GcnNativeRel*);
bool gcn_native_rel_prepare_write(GcnNativeRel*,u32 address,u32 size);
#ifdef __cplusplus
}
#endif
static inline unsigned gcn_native_rel_view_bit(u32 value) {
#if defined(__GNUC__) || defined(__clang__)
    return (unsigned)__builtin_ctz(value);
#else
    unsigned n=0;while(!(value&1u)){value>>=1;++n;}return n;
#endif
}
/* A cache hit requires unchanged observed metadata AND unchanged verified
 * code. Any write, unlink/rebind, code invalidation or observer failure takes
 * the ordinary full resolver. Nothing assumes private SDK data is immutable.
 * fixed_memory is the module's separate MEM1 object, preserving CPU/register
 * alias separation in the native dispatcher. All users run on the CPU owner. */
static inline bool gcn_native_rel_view_resolve(const GcnNativeRelView* v,
    const CPUState* cpu,const u8* fixed_memory,u32 address,u32* canonical,u32* bias) {
    if(!v || v->abi!=GCN_NATIVE_REL_VIEW_ABI || !cpu || cpu!=v->cpu ||
       !fixed_memory || fixed_memory!=v->memory || cpu->ram!=fixed_memory ||
       cpu->ram_size!=v->memory_size || !canonical || !bias || (address&3u) ||
       address<0x80000000u || address-0x80000000u>=v->memory_size ||
       !v->clock.generation || !v->clock.disabled || *v->clock.disabled ||
       !v->failed || *v->failed || !v->catalog || !v->catalog->sections ||
       !v->catalog->count || v->catalog->count>GCN_NATIVE_REL_VIEW_MAX_SECTIONS ||
       !v->bindings || !v->owners || !v->occupied ||
       v->owner_words!=GCN_NATIVE_REL_VIEW_OWNER_WORDS)return false;
    const u32 page=(address-0x80000000u)/4096u;
    if(page>=v->page_count)return false;
    const u64 generation=(u64)*v->clock.generation;
    for(u32 slots=v->occupied[page];slots;slots&=slots-1) {
        const u32 slot=gcn_native_rel_view_bit(slots);
        for(u32 entries=v->owners[page*v->owner_words+slot];entries;entries&=entries-1) {
            const u32 index=slot*32u+gcn_native_rel_view_bit(entries);
            if(index>=v->catalog->count)return false;
            const GcnNativeRelBindingView* b=v->bindings+index;
            const GcnNativeRelSection* s=v->catalog->sections+index;
            if(!b->bound || address<b->start || address-b->start>=s->size)continue;
            if(b->dirty || !b->metadata_valid || b->metadata_generation!=generation)return false;
            *bias=b->start-s->canonical;*canonical=address-*bias;return true;
        }
    }
    return false;
}
#endif
