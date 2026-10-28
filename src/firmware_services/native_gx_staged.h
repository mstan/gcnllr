/* SPDX-License-Identifier: MIT
 * Whole-call memory effects for the bounded native GX executor. Included after
 * GxRun and gx_observed. Original in-place/undo execution remains buildable.
 * No guest/foreign-thread observer runs inside the accepted operation. */
#ifndef GCNLLR_NATIVE_GX_STAGED_H
#define GCNLLR_NATIVE_GX_STAGED_H
GX_RUN u64 gcn_gx_staged_load(GxRun* s,u32 address,u32 size) {
    if(!gx_ram(s,address,size)){s->bad=true;return 0;}
    /* The usual SDK operation repeatedly updates one shadow word. Its last
     * staged store supplies a following load without touching RAM again. */
    if(s->stores) {
        const GxUndo* last=&s->log->undo[s->stores-1];
        if(address>=last->address && size<=last->size && address-last->address<=last->size-size) {
            const u64 value=last->old>>((last->size-size-(address-last->address))*8u);
            return size==8?value:value&(((u64)1<<(size*8u))-1u);
        }
    }
    const u8* original=gx_observed(s,address,size);
    if(!original)return 0;
    u8 bytes[8];memcpy(bytes,original,size);
    /* Preserve partial/unaligned overlap and big-endian byte ordering. */
    for(u32 i=0;i<s->stores;i++) {
        const GxUndo* store=&s->log->undo[i];
        for(u32 j=0;j<store->size;j++) {
            const u32 at=store->address+j;
            if(at>=address && at-address<size)
                bytes[at-address]=(u8)(store->old>>((store->size-j-1u)*8u));
        }
    }
    u64 result=0;for(u32 i=0;i<size;i++)result=(result<<8)|bytes[i];return result;
}
GX_RUN void gcn_gx_staged_store(GxRun* s,u32 address,u64 value,u32 size) {
    if(s->bad || s->fp.bad)return;
    if(s->stores==GX_MAX_STORES || !gx_ram(s,address,size) ||
       (address<GCN_GX_CODE_END && (u64)address+size>GCN_GX_CODE_FIRST)) {s->bad=true;return;}
    /* In staged mode 'old' contains the new value; no actual store or undo
     * observation occurs until successful whole-function retirement. */
    s->log->undo[s->stores++]=(GxUndo){address,size,value};
}
static bool gcn_gx_staged_commit(GxRun* s) {
    struct Range {u32 first,last;} ranges[GX_MAX_STORES];u32 count=0;
    for(u32 n=0;n<s->stores;n++) {
        const GxUndo* write=&s->log->undo[n];u32 first=write->address,last=first+write->size;
        for(u32 i=0;i<count;) {
            if(first<=ranges[i].last && ranges[i].first<=last) {
                if(ranges[i].first<first)first=ranges[i].first;
                if(ranges[i].last>last)last=ranges[i].last;
                ranges[i]=ranges[--count];i=0;
            }else ++i;
        }
        ranges[count++]=(struct Range){first,last};
    }
    /* All ownership preparations precede stores. Only actual written ranges
     * merge: no unwritten holes, no fabricated FIFO or dirty effects. */
    for(u32 i=0;i<count;i++)
        if(!gcn_ipl_writing(s->cpu,ranges[i].first,ranges[i].last-ranges[i].first))return false;
    for(u32 i=0;i<s->stores;i++) {
        const GxUndo* write=&s->log->undo[i];u8* at=s->ram+(write->address-GC_RAM_BASE);
        for(u32 j=0;j<write->size;j++)at[j]=(u8)(write->old>>((write->size-j-1u)*8u));
    }
    return true;
}
#endif
