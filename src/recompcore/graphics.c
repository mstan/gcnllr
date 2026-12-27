/* SPDX-License-Identifier: GPL-3.0-or-later
 * RecompCore/Aurora render service with real CPU-visible GP/CP/PE effects.
 * Register and gather burst rules reuse the maintained Dolphin-derived floor;
 * renderer/frontend/resource ownership belongs to the native service stack.
 */
#include "gcnllr/recompcore_graphics.h"
#include "gc_wii/fifo_reader.h"
#include "gc_wii/reservation.h"
#include "gxruntime/guest_memory_dirty.h"
#include "gcnllr/memory_access.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include "frame_cost.h"
#ifndef GCNLLR_GX_COOPERATIVE_VI
#define GCNLLR_GX_COOPERATIVE_VI 0
#endif
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

enum { PI_FIFO_BASE=0x0C/4,PI_FIFO_END=0x10/4,PI_FIFO_WPTR=0x14/4 };
static bool fail(GcnNativeGraphics* g) {g->failed=true;return false;}
static bool trace;
enum {DRAIN_EXTERNAL,DRAIN_CP_READ,DRAIN_PE_READ,DRAIN_CP_WRITE,DRAIN_PE_WRITE,
      DRAIN_EFB_READ,DRAIN_FIFO_RESET,DRAIN_VI,DRAIN_STOP,DRAIN_COUNT};
static u64 profile_now(void) {
#ifdef _WIN32
    LARGE_INTEGER count,frequency;QueryPerformanceCounter(&count);QueryPerformanceFrequency(&frequency);
    return (u64)(count.QuadPart/frequency.QuadPart)*1000000000ull+
        (u64)(count.QuadPart%frequency.QuadPart)*1000000000ull/(u64)frequency.QuadPart;
#else
    struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);
    return (u64)t.tv_sec*1000000000ull+(u64)t.tv_nsec;
#endif
}
static void profile_report(GcnNativeGraphics* g,bool force) {
    if(!g->profile)return;
    const u64 now=profile_now();
    if(!force && now-g->profile_report_ns<5000000000ull)return;
    g->profile_report_ns=now;
    static const char* names[]={"external","cp-read","pe-read","cp-write","pe-write","efb-read","fifo-reset","vi","stop"};
    fprintf(stderr,"[native-gp-waits] time_ns=%llu",(unsigned long long)now);
    for(u32 i=0;i<DRAIN_COUNT;i++)fprintf(stderr," %s=%llu/%.3f",names[i],
        (unsigned long long)g->drain_calls[i],(double)g->drain_ns[i]/1000000.0);
    fprintf(stderr,"\n");
}
static void bp_write(void* user,u32 reg,u32 value) {
    GcnNativeGraphics* g=user;
    if (reg==0x45 && (value&255u)==2u) {
        if(trace)fprintf(stderr,"[native-pe] finish=%llu pc=%08X msr=%08X bytes=%llu control=%04X\n",
            (unsigned long long)(g->finish_signals+1),g->cpu->pc,g->cpu->msr,
            (unsigned long long)g->bytes,g->pe.reg[GCN_PE_CTRL/2]);
        g->finish_signals++;gcn_pe_set_finish(&g->pe);
    }
    else if (reg==0x47 || reg==0x48) gcn_pe_set_token(&g->pe,(u16)value,reg==0x48);
}
#if GCNLLR_GX_ONE_COPY
static void observe_fifo_memory(GcnNativeGraphics* g,u32 offset,u32 size) {
    g->direct_observed_blocks+=gcn_gx_fifo_owner_observe(&g->direct_fifo,g->cpu->ram,
        g->resident_pages,offset,size);
}
#endif
static bool sliced_residency(const GcnNativeGraphics* g) {
    return (g->renderer->capabilities&
        (GCNLLR_NATIVE_GX_DEFERRED_RETIREMENT|GCNLLR_NATIVE_GX_COPY_RANGE))!=0;
}
/* Invalidate at the logical GPU/FIFO publication. A CPU read that later
 * materializes the same bytes must not invalidate a new reservation. */
static void release_reservation(GcnNativeGraphics* g,u32 offset,u32 size) {
    if(g->cpu->reserve_valid && gcn_reservation_overlaps(g->cpu->reserve_addr&0x1fffffffu,offset,size))
        g->cpu->reserve_valid=false;
}
static int write_copy(void* user,u32 address,const u8* bytes,u32 size,
                      u32 flags,u32 width,u32 height,u32 stride) {
    GcnNativeGraphics* g=user;
    const bool display=(flags&GCNLLR_NATIVE_GX_COPY_DISPLAY)!=0;
    const bool materializing=(flags&GCNLLR_NATIVE_GX_COPY_MATERIALIZING)!=0;
#if GCNLLR_RESIDENT_SLICES
    const bool sliced=materializing && sliced_residency(g);
#else
    const bool sliced=false;
#endif
    u32 offset=address&0x1FFFFFFFu;
    if (!bytes || offset>g->cpu->ram_size || size>g->cpu->ram_size-offset) return fail(g);
    const u32 row_bytes=display ? width*2u:size;
    const u32 rows=display ? height:1u;
    if(display && (!height || width>640 || row_bytes>stride || (u64)height*stride!=size))return fail(g);
    if(materializing && !gcn_memory_guards_allow_write(g->memory_guards,g->cpu->ram,offset,size))return fail(g);
    for(u32 row=0;row<rows;row++) {
        const u32 at=offset+row*stride;
        if(!materializing && !gcn_native_graphics_prepare_memory(g,at,row_bytes,true))return 0;
        if(materializing && !g->materializing)return fail(g);
        /* The GPU writes active pixels, not the unused row pitch. Preserve
         * stride padding and newer owners inside a partially replaced copy.
         * Only surviving slices of the observed immutable generation become
         * RAM; holes already contain newer GPU or actual CPU bytes. */
        u32 cursor=at,last=at+row_bytes;
        while(cursor<last) {
            u32 first=cursor,length=last-cursor;
            if(sliced && !gcn_resident_memory_next_span(g->resident,g->materializing_token,
                    cursor,last-cursor,&first,&length))break;
            if(!gcn_memory_watch_prepare_write(g->memory_watch,first,length))return fail(g);
            if(!materializing) {
                release_reservation(g,first,length);
                if(g->written)g->written(g->written_user,first,length);
            }
            if(g_mem_write_journal)g_mem_write_journal(first,length,g_mem_write_journal_user);
            memcpy(g->cpu->ram+first,bytes+(size_t)row*stride+first-at,length);
            dol_guest_memory_dirty_mark(first,length);cursor=first+length;
        }
    }
    if(!materializing) {
        g->copies++;
        if(display) {
            g->xfb_generation++;
            gcn_frame_mark(g->frame_cost,GCN_FIELD_DISPLAY_COPY,
                g->guest_cycles?*g->guest_cycles:0,address);
            gcn_frame_display_copy(g->frame_cost,offset,size);
        }
    }
    return 1;
}
#if GCNLLR_GPU_RESOURCE_EPOCHS
/* The synchronous FIFO and machine are the only owners of this byte map.
 * Bit 4 is write-only for scalar reads (DR_NATIVE_WRITE_ONLY_MASK). Mixed
 * read/write handles and stack spans must still treat it as observed. */
enum { RESOURCE_PAGE=4u };
_Static_assert(!(RESOURCE_PAGE&(GCN_RESIDENT_PAGE_FLAG|GCN_GX_FIFO_PAGE_FLAG)), "MEM1 observer collision");
int gcn_native_graphics_resource_epoch(void* user,uint32_t address,uint32_t size,uint64_t* epoch) {
    GcnNativeGraphics* g=user;
    const u32 offset=address&0x1fffffffu;
    if(!g->resident_pages || !size || offset>=g->cpu->ram_size || size>g->cpu->ram_size-offset ||
       !dol_guest_memory_write_epoch(offset,size,epoch))return 0;
    for(u32 p=offset>>12,last=(offset+size-1u)>>12;p<=last;++p) {
        if(!(g->resident_pages[p]&RESOURCE_PAGE)) {
            g->resource_bounds[p]=((u64)(offset+size)<<32)|offset;
            g->resident_pages[p]|=RESOURCE_PAGE;
            ++g->resource_arms;
        } else {
            /* Multiple resources may occupy a page. Gaps in the envelope
             * remain conservative until the next write invalidates it. */
            const u64 range=g->resource_bounds[p];
            u32 lo=gcn_resident_page_first(range),hi=gcn_resident_page_limit(range);
            if(offset<lo)lo=offset;
            if(offset+size>hi)hi=offset+size;
            g->resource_bounds[p]=((u64)hi<<32)|lo;
        }
    }
    return 1;
}
#endif
enum { MEMORY_COPY_PAGE=1u, MEMORY_COPY_BYTES=2u, MEMORY_FIFO_BYTES=4u };

static unsigned memory_owners(const GcnNativeGraphics* g,u32 offset,u32 size) {
    const u32 limit=offset+size;
    unsigned result=0;
#if GCNLLR_GX_ONE_COPY
    const bool in_fifo=gcn_resident_page_overlaps(g->direct_fifo.memory_range,offset,limit);
#endif
    for(u32 page=offset>>12,last=(limit-1u)>>12;page<=last;++page) {
        const u8 owners=g->resident_pages[page];
#if GCNLLR_GX_ONE_COPY
        if(in_fifo && (owners&GCN_GX_FIFO_PAGE_FLAG))result|=MEMORY_FIFO_BYTES;
#endif
        if(owners&GCN_RESIDENT_PAGE_FLAG) {
            result|=MEMORY_COPY_PAGE;
            if(gcn_resident_page_overlaps(g->resident_bounds[page],offset,limit))result|=MEMORY_COPY_BYTES;
        }
    }
    return result;
}

bool gcn_native_graphics_prepare_memory(GcnNativeGraphics* g,u32 offset,u32 size,bool writing) {
    if(g->failed)return false;
    if(!g->resident)return true;
    if(offset>g->cpu->ram_size || size>g->cpu->ram_size-offset)return fail(g);
    if(!size)return true;
    ++g->prepares[writing];
#if GCNLLR_GPU_RESOURCE_EPOCHS
    if(g->resident_pages[offset>>12]&RESOURCE_PAGE)++g->resource_prepares[writing];
    if(writing) {
        for(u32 p=offset>>12,last=(offset+size-1u)>>12;p<=last;++p) {
            if(!(g->resident_pages[p]&RESOURCE_PAGE) ||
               !gcn_resident_page_overlaps(g->resource_bounds[p],offset,offset+size))continue;
            g->resident_pages[p]&=(u8)~RESOURCE_PAGE;
            dol_guest_memory_dirty_mark(p<<12,4096);
            ++g->resource_traps;
        }
    }
#endif
    const unsigned owners=memory_owners(g,offset,size);
#if GCNLLR_GX_ONE_COPY
    if(owners&MEMORY_FIFO_BYTES)observe_fifo_memory(g,offset,size);
#endif
    if(!(owners&MEMORY_COPY_BYTES)) {
        g->resident_bound_skips+=(owners&MEMORY_COPY_PAGE)!=0;
        return true;
    }
    const u32 before=gcn_resident_memory_stats(g->resident).owned;
    const bool ok=writing ? gcn_resident_memory_prepare_write(g->resident,offset,size,false) :
        gcn_resident_memory_prepare_read(g->resident,offset,size);
    /* A CPU/DMA store after a resident scanout changes the selected bytes.
     * Representation-only reads and padding-only writes do not dirty VI. */
    if(ok && writing && gcn_resident_memory_stats(g->resident).owned<before)++g->xfb_generation;
    return (ok && gcn_memory_guards_refresh(g->memory_guards)) || fail(g);
}
static bool materialize(void* user,const GcnResidentCopy* copy) {
    GcnNativeGraphics* g=user;
    if(g->materializing || !g->renderer || !g->renderer->materialize_copy)return fail(g);
    g->materializing=true;g->materializing_token=copy->token;
    const bool ok=g->renderer->materialize_copy(copy->token)!=0;
    g->materializing=false;g->materializing_token=0;
    return ok || fail(g);
}
static void release(void* user,const GcnResidentCopy* copy) {
    GcnNativeGraphics* g=user;
    g->renderer->release_copy(copy->token);
}
bool gcn_native_graphics_residency(GcnNativeGraphics* g,u8* pages,u32 count) {
    if(!g || g->resident || g->renderer || !pages || count<g->cpu->ram_size/4096u)return false;
    const GcnResidentMemoryConfig config={g->cpu->ram_size,4096u,32u,pages,count,materialize,release,g};
    g->resident=gcn_resident_memory_create_gpu(&config);
    if(g->resident) {
        g->resident_pages=pages;
        g->resident_bounds=gcn_resident_memory_page_bounds(g->resident);
    }
    return g->resident!=NULL;
}
static int materialize_page(void* user,const GcnResidentCopy* copy,u32 offset,u32 size) {
    GcnNativeGraphics* g=user;
    if(g->materializing || !g->renderer) {fail(g);return -1;}
    if(!(g->renderer->capabilities&GCNLLR_NATIVE_GX_COPY_RANGE))return 0;
    const GcnResidentRows* rows=&copy->destination;
    const u32 first=offset>rows->offset?offset:rows->offset;
    const u32 end=rows->offset+rows->row_bytes*rows->rows;
    const u32 last=offset+size<end?offset+size:end;
    if(first>=last || ((first|last)&3u))return 0;
    g->materializing=true;g->materializing_token=copy->token;
    const int result=g->renderer->materialize_copy_range(copy->token,first-rows->offset,last-first);
    g->materializing=false;g->materializing_token=0;
    return result;
}
static bool resolve_guard(void* user,u32 offset,bool writing) {
    GcnNativeGraphics* g=user;
    if(writing)++g->guard_writes;else ++g->guard_reads;
    if(!gcn_resident_memory_owned_range(g->resident,offset,1))++g->guard_neighbors;
    const bool ok=gcn_resident_memory_prepare_page(g->resident,offset,writing,materialize_page);
    if(ok && writing)++g->xfb_generation;
    return ok || fail(g);
}
bool gcn_native_graphics_protect_aliases(GcnNativeGraphics* g,u8* const* views,u32 count) {
    if(!g || !g->resident || g->renderer || g->memory_guards || g->memory_watch)return false;
    g->memory_guards=gcn_memory_guards_open(views,count,g->cpu->ram_size,g->resident_pages,resolve_guard,g);
    return g->memory_guards!=NULL;
}
static int own_copy(void* user,const GcnllrNativeGxCopy* copy) {
    GcnNativeGraphics* g=user;
    if(!copy || !g->resident || !copy->row_bytes || !copy->rows ||
       (copy->flags&~GCNLLR_NATIVE_GX_COPY_DISPLAY) ||
       copy->address>=g->cpu->ram_size || copy->stride<copy->row_bytes ||
       (u64)(copy->rows-1)*copy->stride+copy->row_bytes>g->cpu->ram_size-copy->address)return fail(g);
    /* Invalidate executable identities at logical publication, before PE.
     * Materializing later is a representation change, not the first write. */
    for(u32 row=0;row<copy->rows;row++) {
        const u32 at=copy->address+row*copy->stride;
#if GCNLLR_GX_ONE_COPY
        observe_fifo_memory(g,at,copy->row_bytes);
#endif
        release_reservation(g,at,copy->row_bytes);
        if(g->written)g->written(g->written_user,at,copy->row_bytes);
        if(g_mem_write_journal)g_mem_write_journal(at,copy->row_bytes,g_mem_write_journal_user);
    }
    const GcnResidentRows rows={copy->address,copy->row_bytes,copy->rows,copy->stride};
    const bool sliced=g->renderer && sliced_residency(g) &&
        ((copy->flags&GCNLLR_NATIVE_GX_COPY_DISPLAY) ||
         (g->renderer->capabilities&GCNLLR_NATIVE_GX_SLICED_TEXTURE_COPIES));
    if(!(sliced ? gcn_resident_memory_publish_slices(g->resident,copy->token,&rows,NULL) :
                 gcn_resident_memory_publish(g->resident,copy->token,&rows,NULL)))return fail(g);
    /* Ownership transferred even if the OS now rejects its protection.
     * Keep the token alive for teardown and fail at the calling boundary. */
    if(!gcn_memory_guards_refresh(g->memory_guards))g->failed=true;
    for(u32 row=0;row<copy->rows;row++)
        dol_guest_memory_dirty_mark(copy->address+row*copy->stride,copy->row_bytes);
    ++g->copies;
    if(copy->flags&GCNLLR_NATIVE_GX_COPY_DISPLAY) {
        ++g->xfb_generation;
        gcn_frame_mark(g->frame_cost,GCN_FIELD_DISPLAY_COPY,
            g->guest_cycles?*g->guest_cycles:0,copy->address);
        gcn_frame_display_copy(g->frame_cost,copy->address,
            (copy->rows-1u)*copy->stride+copy->row_bytes);
    }
    return 1;
}
static int pending_read(void* user,u32 address,u32 size) {
    GcnNativeGraphics* g=user;
    const u32 offset=address&0x1fffffffu;
#if GCNLLR_GX_ONE_COPY
    const GcnGxFifoOwner* fifo=&g->direct_fifo;
    if(size && fifo->storage && offset<fifo->start+fifo->size &&
       (u64)offset+size>fifo->start && size<=g->cpu->ram_size-offset) {
        for(u32 page=offset>>12,last=(offset+size-1u)>>12;page<=last;++page)
            if(g->resident_pages[page]&GCN_GX_FIFO_PAGE_FLAG)return 1;
    }
#endif
    return gcn_resident_memory_pending(g->resident,offset,size);
}
static int prepare_read(void* user,u32 address,u32 size) {
    ++((GcnNativeGraphics*)user)->renderer_prepares;
    return gcn_native_graphics_prepare_memory(user,address&0x1fffffffu,size,false);
}
static int retire_copy(void* user,u64 token) {
    GcnNativeGraphics* g=user;
    return (g->resident && gcn_resident_memory_complete(g->resident,token) &&
            gcn_memory_guards_refresh(g->memory_guards)) || fail(g);
}
void gcn_native_graphics_init(GcnNativeGraphics* g,CPUState* cpu,u32* pi) {
    memset(g,0,sizeof(*g));g->cpu=cpu;g->pi=pi;
    trace=getenv("GCNLLR_GPU_TRACE")!=NULL;
    g->profile=getenv("GCNLLR_GX_PROFILE")!=NULL;
    if(g->profile)g->profile_report_ns=profile_now();
    gcn_cp_init(&g->cp);gcn_pe_init(&g->pe);
}
static int memory_epoch(void* user,uint32_t address,uint32_t size,uint64_t* epoch) {
    GcnNativeGraphics* g=user;
    return gcn_memory_watch_epoch(g->memory_watch,address&0x1FFFFFFFu,size,epoch);
}
static int texture_epoch(void* user,uint32_t address,uint32_t size,uint64_t* epoch) {
    GcnNativeGraphics* g=user;const uint32_t offset=address&0x1FFFFFFFu;
    return size && offset<g->cpu->ram_size && size<=g->cpu->ram_size-offset &&
        dol_guest_memory_dirty_epoch(offset,size,epoch);
}
bool gcn_native_graphics_start(GcnNativeGraphics* g,const GcnllrNativeGxApi* renderer,
                               const char* data,const char* cache,bool hidden) {
    if (!renderer || renderer->abi!=GCNLLR_NATIVE_GX_ABI || g->renderer) return false;
    GcnllrNativeGxConfig config={0};
    const char* title = getenv("GCN_WINDOW_TITLE");
    config.abi=GCNLLR_NATIVE_GX_ABI;config.title=title && *title ? title:"Nintendo GameCube";
    config.data_directory=data;config.cache_directory=cache;config.hidden=hidden;
    config.mem1=g->cpu->ram;config.mem1_size=g->cpu->ram_size;
    config.user=g;config.bp_write=bp_write;config.write_copy=write_copy;
    if(g->resident) {
        if(!(renderer->capabilities&GCNLLR_NATIVE_GX_RESIDENT_COPY) || !renderer->materialize_copy ||
           !renderer->release_copy || !renderer->present_copy)return fail(g);
        config.own_copy=own_copy;config.pending_read=pending_read;config.prepare_read=prepare_read;
        config.retire_copy=retire_copy;
        if((renderer->capabilities&GCNLLR_NATIVE_GX_COPY_RANGE) && !renderer->materialize_copy_range)return fail(g);
    }
    if((renderer->capabilities&GCNLLR_NATIVE_GX_STREAMED_COPY) && !g->resident)return fail(g);
    /* A host page-write watch observes every actual store, including generated
     * raw stores and device DMA. Without it, compare actual texture bytes. */
    if(g->memory_watch)config.memory_epoch=memory_epoch;
#if GCNLLR_GPU_RESOURCE_EPOCHS
    if(!g->resident_pages || g->memory_watch || g->memory_guards)return fail(g);
    config.memory_epoch=gcn_native_graphics_resource_epoch;
#endif
#if GCNLLR_GPU_VISIBLE_CACHE
    config.texture_epoch=texture_epoch;
#endif
    if (!renderer->start(&config)) return false;
    g->renderer=renderer;return true;
}
static bool submit_batch(GcnNativeGraphics* g) {
    if (g->failed) return false;
#if GCNLLR_GX_ONE_COPY
    GcnGxFifoOwner* fifo=&g->direct_fifo;
    if(fifo->ready_size) {
        const GcnFramePhase previous=gcn_frame_phase(g->frame_cost,GCN_FRAME_GX);
        const bool ok=g->renderer && g->renderer->fifo(fifo->storage+fifo->ready_start,fifo->ready_size);
        gcn_frame_phase(g->frame_cost,previous);
        if(!ok || g->failed)return fail(g);
        g->publication_pending=true;
        fifo->ready_size=0;
    }
#endif
    if (!g->batch_size) return true;
    const GcnFramePhase previous=gcn_frame_phase(g->frame_cost,GCN_FRAME_GX);
    const bool submitted=g->renderer && g->renderer->fifo(g->batch,g->batch_size);
    gcn_frame_phase(g->frame_cost,previous);
    if(!submitted || g->failed)return fail(g);
#if GCNLLR_GX_ONE_COPY
    g->publication_pending=true;
#endif
    g->batch_size=0;return true;
}
/* A CP breakpoint holds commands in guest RAM, sometimes for most of a
 * frame. Flush the batch before changing the view, at the consumer's
 * position. Never advance a breakpoint or insert markers in guest RAM. */
static bool apply_ui_change(GcnNativeGraphics* g,const GcnUiFifoChange* change) {
    return (submit_batch(g) && g->ui_transform &&
            g->ui_transform(change->scale,1.f,change->anchor,0.f)) || fail(g);
}
bool gcn_native_graphics_ui_view(GcnNativeGraphics* g,float scale,float anchor) {
    if(!gcn_native_graphics_flush_gather(g))return false;
    GcnUiFifo* q=&g->ui_fifo;
    const u32 pending=gcn_cp_fifo_rw_distance(&g->cp);
    const GcnUiFifoChange change={q->consumed+pending,scale,anchor};
    if(!pending)return apply_ui_change(g,&change);
    if(pending%GCN_CP_GATHER_PIPE_SIZE)return fail(g);
    const u32 end=q->first+q->count;
    if(q->count) {
        GcnUiFifoChange* last=&q->changes[(end-1)%GCN_UI_FIFO_CAPACITY];
        if(last->position==change.position) {
            /* No commands were submitted between these two scopes. */
            *last=change;
            return true;
        }
    }
    if(q->count==GCN_UI_FIFO_CAPACITY)return fail(g);
    q->changes[end%GCN_UI_FIFO_CAPACITY]=change;
    ++q->count;
    return true;
}
static bool ingest_fifo(void* user,u32 address) {
    GcnNativeGraphics* g=user;
    const u32 offset=address&0x1FFFFFFFu;
    if (offset>g->cpu->ram_size || 32u>g->cpu->ram_size-offset) return fail(g);
    ++g->fifo_prepares[0];
    if(!gcn_native_graphics_prepare_memory(g,offset,32,false))return false;
    if (g->batch_size==sizeof(g->batch) && !submit_batch(g)) return false;
    memcpy(g->batch+g->batch_size,g->cpu->ram+offset,32);g->batch_size+=32;
    return true;
}
static bool committed_fifo(void* user) {
    GcnNativeGraphics* g=user;
    GcnUiFifo* q=&g->ui_fifo;
    if(q->count) {
        q->consumed+=GCN_CP_GATHER_PIPE_SIZE;
        const GcnUiFifoChange* next=&q->changes[q->first];
        if(q->consumed==next->position) {
            if(!apply_ui_change(g,next))return false;
            q->first=(q->first+1)%GCN_UI_FIFO_CAPACITY;
            if(!--q->count) {
                q->first=0;
                q->consumed=0;
            }
        }
    }
    return true;
}
static bool consume(GcnNativeGraphics* g) {
    return gcn_cp_consume_pending(&g->cp,g,ingest_fifo,committed_fifo);
}
static void public_gather_published(void* user,u32 at,const u8* bytes,bool stored) {
    (void)user;(void)bytes;(void)stored;
    dol_guest_memory_dirty_mark(at&0x1fffffffu,GCN_CP_GATHER_PIPE_SIZE);
}
static bool burst(GcnNativeGraphics* g) {
    const u32 wptr=g->pi[PI_FIFO_WPTR],offset=wptr&0x1FFFFFFFu;
    if(trace && g->cp.gp_link_enable && g->cp.gp_read_enable &&
       !gcn_cp_fifo_rw_distance(&g->cp) && (gcn_cp_fifo_read_pointer(&g->cp)&0x1FFFFFFFu)!=offset)
        fprintf(stderr,"[native-gp] pointer-mismatch pc=%08X pi=%08X..%08X:%08X cp-rptr=%08X burst=%llu\n",
            g->cpu->pc,g->pi[PI_FIFO_BASE],g->pi[PI_FIFO_END],wptr,gcn_cp_fifo_read_pointer(&g->cp),(unsigned long long)g->bursts);
    if (offset>g->cpu->ram_size || 32u>g->cpu->ram_size-offset) return fail(g);
    ++g->fifo_prepares[1];
    if(!gcn_native_graphics_prepare_memory(g,offset,32,true))return false;
    if (g_mem_write_journal) g_mem_write_journal(offset,32,g_mem_write_journal_user);
    release_reservation(g,offset,32);
    gcn_cp_publish_gather(&g->cp,&g->pi[PI_FIFO_WPTR],wptr,&g->pi[PI_FIFO_BASE],
                          &g->pi[PI_FIFO_END],g->cpu->ram+offset,g->gather,g,
                          public_gather_published,&g->bursts);
    return consume(g);
}
#if GCNLLR_NATIVE_PIPELINE || GCNLLR_GX_ONE_COPY
static u32 fifo_register(const GcnCp* cp,u32 low) {
    return (u32)cp->reg[low/2] | (u32)cp->reg[low/2+1]<<16;
}
#endif
#if GCNLLR_NATIVE_PIPELINE && !GCNLLR_GX_ONE_COPY
/* A linked, empty FIFO can preserve its real RAM bytes and CP transitions
 * while handing the producer bytes directly to native draw preparation.
 * Unlinked FIFOs, breakpoints, malformed rings and queued reads use the floor. */
static u32 native_ingress(GcnNativeGraphics* g,const u8* bytes,u32 size) {
    const u32 at=g->pi[PI_FIFO_WPTR],base=g->pi[PI_FIFO_BASE],end=g->pi[PI_FIFO_END];
    if(size<32 || g->gather_size || !g->cp.gp_link_enable || !g->cp.gp_read_enable ||
       g->cp.bp_enable || gcn_cp_fifo_rw_distance(&g->cp) || (at|base|end)&31u ||
       base>end || at<base || at>end || end>=g->cpu->ram_size || 32u>g->cpu->ram_size-end ||
       gcn_cp_fifo_read_pointer(&g->cp)!=at || fifo_register(&g->cp,GCN_CP_FIFO_BASE_LO)!=base ||
       fifo_register(&g->cp,GCN_CP_FIFO_END_LO)!=end)return 0;
    if(g->batch_size==sizeof(g->batch) && !submit_batch(g))return 0;
    u32 count=size&~31u;
    if(count>end-at+32u)count=end-at+32u;
    if(count>sizeof(g->batch)-g->batch_size)count=(u32)sizeof(g->batch)-g->batch_size;
    const uintptr_t src=(uintptr_t)bytes,dst=(uintptr_t)(g->cpu->ram+at);
    if(src<dst+count && dst<src+count)return 0;
    if(gcn_native_memory_pending_range(at,count) && !gcn_native_graphics_prepare_memory(g,at,count,true))return 0;
    if(g_mem_write_journal)g_mem_write_journal(at,count,g_mem_write_journal_user);
    release_reservation(g,at,count);
    memcpy(g->cpu->ram+at,bytes,count);dol_guest_memory_dirty_mark(at,count);
    memcpy(g->batch+g->batch_size,bytes,count);g->batch_size+=count;
    u32 pointer=at;
    for(u32 n=0;n<count;n+=32) {
        pointer=pointer==end?base:pointer+32;g->pi[PI_FIFO_WPTR]=pointer;++g->bursts;
        gcn_cp_gather_pipe_bursted(&g->cp,pointer);gcn_cp_gpu_consume_chunk(&g->cp);
    }
    return count;
}
#endif
#if GCNLLR_GX_ONE_COPY
static bool begin_direct_gather(GcnNativeGraphics* g) {
    const u32 at=g->pi[PI_FIFO_WPTR],base=g->pi[PI_FIFO_BASE],end=g->pi[PI_FIFO_END];
    if(!g->resident_pages){++g->gather_reject[0];return false;}
    if(!g->cp.gp_link_enable){++g->gather_reject[1];return false;}
    if(!g->cp.gp_read_enable){++g->gather_reject[2];return false;}
    if(gcn_cp_at_breakpoint(&g->cp)){++g->gather_reject[3];return false;}
    if(gcn_cp_fifo_rw_distance(&g->cp)){++g->gather_reject[4];return false;}
    if((at|base|end)&31u){++g->gather_reject[5];return false;}
    if(base>end || at<base || at>end || end>=g->cpu->ram_size || 32u>g->cpu->ram_size-end){++g->gather_reject[6];return false;}
    if(gcn_cp_fifo_read_pointer(&g->cp)!=at){++g->gather_reject[7];return false;}
    if(fifo_register(&g->cp,GCN_CP_FIFO_BASE_LO)!=base){++g->gather_reject[8];return false;}
    if(fifo_register(&g->cp,GCN_CP_FIFO_END_LO)!=end){++g->gather_reject[9];return false;}
    GcnGxFifoOwner* fifo=&g->direct_fifo;
    if(!gcn_gx_fifo_owner_matches(fifo,base,end)) {
        if(!submit_batch(g))return false;
        if(fifo->storage) {
            ++g->direct_rebinds;
            g->direct_reclaimed_blocks+=gcn_gx_fifo_owner_close(fifo,g->cpu->ram,g->resident_pages);
        }
        if(!gcn_gx_fifo_owner_open(fifo,base,end,at))return fail(g);
    }
    if((g->batch_size || !gcn_gx_fifo_owner_contiguous(fifo) || fifo->ready_size==sizeof(g->batch)) &&
       !submit_batch(g))return false;
    g->direct_reclaimed_blocks+=gcn_gx_fifo_owner_reserve(fifo,g->cpu->ram,g->resident_pages,at);
    return true;
}
static bool commit_direct_gather(GcnNativeGraphics* g) {
    const u32 at=g->pi[PI_FIFO_WPTR],next=at==g->pi[PI_FIFO_END]?g->pi[PI_FIFO_BASE]:at+32u;
    if((g->resident_pages[at>>12]&GCN_RESIDENT_PAGE_FLAG) && !gcn_native_graphics_prepare_memory(g,at,32,true))
        return false;
    release_reservation(g,at,32);
    gcn_gx_fifo_owner_commit(&g->direct_fifo,g->resident_pages,at,next);
    if(g_mem_write_journal)g_mem_write_journal(at,32,g_mem_write_journal_user);
    dol_guest_memory_dirty_mark(at,32);
    g->pi[PI_FIFO_WPTR]=next;++g->bursts;g->direct_bytes+=32;
    /* begin_direct_gather admitted an empty linked ring with a synchronous
     * reader on this exact block. Both status samples see a distance of
     * zero. Without a breakpoint or asserted IRQ, only the pointers change.
     * PI and CP writes revoke the reservation before changing any register. */
    GcnCp* cp=&g->cp;
    if(!cp->bp_enable && !cp->irq_level && !cp->lo_wm_int) {
        cp->reg[GCN_CP_FIFO_WPTR_LO/2]=cp->reg[GCN_CP_FIFO_RPTR_LO/2]=(u16)next;
        cp->reg[GCN_CP_FIFO_WPTR_LO/2+1]=cp->reg[GCN_CP_FIFO_RPTR_LO/2+1]=(u16)(next>>16);
        ++g->linked_bursts;
        return true;
    }
    gcn_cp_gather_pipe_bursted(cp,next);gcn_cp_gpu_consume_chunk(cp);
    if(gcn_cp_at_breakpoint(cp)) {
        ++g->direct_breakpoints;
        return submit_batch(g);
    }
    return true;
}
/* The owner can grant the next private slot at publication if no older
 * logical address still uses it. Host wrap, batch submission, redirection,
 * reclaim and breakpoints continue to use begin_direct_gather. A grant
 * alone never publishes any bytes or advances the clock. */
bool gcn_native_graphics_finish_word(GcnNativeGraphics* g,u32 size,u32 value) {
    GcnGxFifoOwner* fifo=&g->direct_fifo;
    u8* out=fifo->storage+fifo->cursor+g->gather_size;
    if(size==4) {
        out[0]=(u8)(value>>24);out[1]=(u8)(value>>16);
        out[2]=(u8)(value>>8);out[3]=(u8)value;
    } else if(size==2) {
        out[0]=(u8)(value>>8);out[1]=(u8)value;
    } else *out=(u8)value;
    g->gather_size=0;
    g->direct_gather=false;
    if(!commit_direct_gather(g))return false;
    g->bytes+=size;
    if(!g->cp.bp_enable && fifo->cursor && fifo->ready_size<sizeof(g->batch)) {
        const u32 old=fifo->slots[fifo->cursor/GCN_GX_FIFO_BLOCK];
        if(!old || fifo->locations[old-1u]!=fifo->cursor+1u) {
            g->direct_gather=true;
            ++g->chained_bursts;
        }
    }
    return true;
}

static void preserve_partial_gather(GcnNativeGraphics* g) {
    if(g->direct_gather && g->gather_size)
        memcpy(g->gather,g->direct_fifo.storage+g->direct_fifo.cursor,g->gather_size);
    g->direct_gather=false;
}
#endif
static u8* gather_target(GcnNativeGraphics* g) {
#if GCNLLR_GX_ONE_COPY
    if(!g->gather_size)g->direct_gather=begin_direct_gather(g);
    if(g->direct_gather)return g->direct_fifo.storage+g->direct_fifo.cursor;
#endif
    return g->gather;
}
static bool complete_gather(GcnNativeGraphics* g) {
    g->gather_size=0;
#if GCNLLR_GX_ONE_COPY
    if(g->direct_gather) {
        g->direct_gather=false;
        return commit_direct_gather(g);
    }
    if(g->direct_fifo.ready_size && !submit_batch(g))return false;
#endif
    return burst(g);
}
static bool drain_reason(GcnNativeGraphics* g,u32 reason) {
    const u64 begin=g->profile?profile_now():0;
    bool ok=consume(g) && submit_batch(g);
    if(ok && g->renderer) {
        const GcnFramePhase previous=gcn_frame_phase(g->frame_cost,GCN_FRAME_GX_DRAIN);
        if(!g->renderer->drain())ok=fail(g);
        else g->publication_pending=false;
        gcn_frame_phase(g->frame_cost,previous);
    }
    if(g->profile){++g->drain_calls[reason];g->drain_ns[reason]+=profile_now()-begin;}
    return ok && !g->failed;
}
static bool service_publication(GcnNativeGraphics* g) {
    if(g->renderer && g->renderer->service && !g->renderer->service())return fail(g);
    g->publication_pending=false;
    return !g->failed;
}
/* A PE register observes completed device effects, not the end of all queued
 * graphics work. The cooperative group submits preceding FIFO bytes and
 * serves ready owner effects without forcing later command completion. The
 * worker still publishes real copies before the ordered BP finish/token.
 * EFB peeks, explicit drains, reset and shutdown retain their full barriers.
 * Synchronous providers without an effect service retain the blocking floor. */
static bool observe_pe(GcnNativeGraphics* g,u32 reason) {
#if GCNLLR_GX_COOPERATIVE_VI
    if(g->renderer && g->renderer->service) {
        const u64 begin=g->profile?profile_now():0;
        const bool ok=consume(g) && submit_batch(g) && service_publication(g);
        if(g->profile){++g->drain_calls[reason];g->drain_ns[reason]+=profile_now()-begin;}
        return ok && !g->failed;
    }
#endif
    return drain_reason(g,reason);
}
/* The native command processor consumes the RAM ring on the machine owner.
 * Its controls, watermarks, IRQs and pointers do not depend on rasterization
 * or readback. Submit preceding bytes in order, but leave rendering completion
 * to earned GPU service, PE observations, EFB reads and explicit fences.
 * The build-selected blocking implementation remains the reference path. */
static bool observe_cp(GcnNativeGraphics* g,u32 reason) {
#if GCNLLR_GX_COOPERATIVE_VI
    const u64 begin=g->profile?profile_now():0;
    const bool ok=consume(g) && submit_batch(g);
    if(g->profile){++g->drain_calls[reason];g->drain_ns[reason]+=profile_now()-begin;}
    return ok && !g->failed;
#else
    return drain_reason(g,reason);
#endif
}
// Submit only bytes admitted by CP. The point query itself is queued at
// this position and does not require retirement of unrelated GPU copies.
bool gcn_native_graphics_submit_points(GcnNativeGraphics* g) {
    return consume(g) && submit_batch(g) && !g->failed;
}
bool gcn_native_graphics_drain(GcnNativeGraphics* g) {
    return drain_reason(g,DRAIN_EXTERNAL);
}
bool gcn_native_graphics_gather_bytes(GcnNativeGraphics* g,const u8* bytes,u32 size) {
    if(g->failed)return false;
    if((!bytes && size) || !g->renderer)return fail(g);
    const u32 original=size;
    while(size) {
#if GCNLLR_NATIVE_PIPELINE && !GCNLLR_GX_ONE_COPY
        const u32 native=native_ingress(g,bytes,size);
        if(g->failed)return false;
        if(native){bytes+=native;size-=native;continue;}
#endif
        u8* target=gather_target(g);
        if(g->failed)return false;
        const u32 available=32u-g->gather_size;
        const u32 part=size<available?size:available;
        memcpy(target+g->gather_size,bytes,part);g->gather_size+=part;bytes+=part;size-=part;
        if(g->gather_size==32u && !complete_gather(g))return false;
    }
    g->bytes+=original;return true;
}
bool gcn_native_graphics_advance(GcnNativeGraphics* g,u64 cycles) {
    if (g->failed) return false;
    g->elapsed+=cycles;
    if (g->elapsed<12288) return true;
    g->elapsed%=12288;
    return consume(g) && submit_batch(g) && service_publication(g);
}
bool gcn_native_graphics_flush_gather(GcnNativeGraphics* g) {
    /* Match GXFlush's command boundary. NOPs complete an occupied gather
     * burst without a GPU execution barrier. */
    static const u8 pad[32]={0};
    return (!g->gather_size || gcn_native_graphics_gather_bytes(g,pad,32u-g->gather_size)) &&
           consume(g) && submit_batch(g);
}
bool gcn_native_graphics_read(GcnNativeGraphics* g,u32 address,u8 size,u64* value) {
    if(size==4 && (address==0xCC00300Cu || address==0xCC003010u || address==0xCC003014u)) {
        *value=g->pi[(address-0xCC003000u)/4];return true;
    }
    if (address>=GCN_CP_BASE && (u64)address+size<=GCN_CP_BASE+GCN_CP_SIZE) {
        *value=observe_cp(g,DRAIN_CP_READ)?gcn_cp_read(&g->cp,g->cpu,address,size):0;return true;
    }
    if (address>=GCN_PE_BASE && (u64)address+size<=GCN_PE_BASE+GCN_PE_SIZE) {
        *value=observe_pe(g,DRAIN_PE_READ)?gcn_pe_read(&g->pe,g->cpu,address,size):0;return true;
    }
    if (address>=0xC8000000u && address<0xCC000000u) {
        const u32 kind=address&0x00C00000u;
        u32 result=0;
        if (size!=4 || (kind!=0 && kind!=0x00400000) || !g->renderer ||
            !drain_reason(g,DRAIN_EFB_READ) ||
            !g->renderer->peek(kind!=0,(u16)((address>>2)&1023u),(u16)((address>>12)&1023u),&result)) fail(g);
        else {++g->efb_peeks;++g->efb_peek_downloads;g->efb_peek_download_bytes+=4;}
        *value=result;return true;
    }
    return false;
}
bool gcn_native_graphics_write(GcnNativeGraphics* g,u32 address,u8 size,u64 value) {
    if(size==4 && (address==0xCC00300Cu || address==0xCC003010u || address==0xCC003014u)) {
        /* PI and CP name the same physical, 32-byte-aligned ring. SDK code
         * writes END as base+size-4. Keeping its low bits would prevent the
         * gather writer from wrapping while the masked CP reader wraps. */
#if GCNLLR_GX_ONE_COPY
        preserve_partial_gather(g);
#endif
        g->pi[(address-0xCC003000u)/4]=(u32)value&0x03FFFFE0u;return true;
    }
    if (address>=GCN_CP_BASE && (u64)address+size<=GCN_CP_BASE+GCN_CP_SIZE) {
        if(observe_cp(g,DRAIN_CP_WRITE)) {
#if GCNLLR_GX_ONE_COPY
            preserve_partial_gather(g);
#endif
#if GCNLLR_GX_ONE_COPY
            const bool armed=g->cp.bp_enable,stopped=gcn_cp_at_breakpoint(&g->cp);
#endif
            const u32 distance=gcn_cp_fifo_rw_distance(&g->cp);
            const u32 reader=gcn_cp_fifo_read_pointer(&g->cp);
            gcn_cp_write(&g->cp,g->cpu,address,(u32)value,size);
            /* Reprogramming the read cursor or discarding queued bytes
             * invalidates their positions. Retain the producer's last view. */
            GcnUiFifo* q=&g->ui_fifo;
            if(q->count && (reader!=gcn_cp_fifo_read_pointer(&g->cp) ||
                            distance!=gcn_cp_fifo_rw_distance(&g->cp))) {
                const u32 last=(q->first+q->count-1)%GCN_UI_FIFO_CAPACITY;
                if(!apply_ui_change(g,&q->changes[last]))return true;
                q->first=q->count=0;
                q->consumed=0;
            }
#if GCNLLR_GX_ONE_COPY
            g->cp_breakpoint_arms+=!armed && g->cp.bp_enable;
            g->cp_control_stops+=!stopped && gcn_cp_at_breakpoint(&g->cp);
#endif
            consume(g);
        }
        return true;
    }
    if (address>=GCN_PE_BASE && (u64)address+size<=GCN_PE_BASE+GCN_PE_SIZE) {
        if(trace && address==GCN_PE_BASE+GCN_PE_CTRL)fprintf(stderr,"[native-pe] control pc=%08X msr=%08X value=%04X finish=%llu bytes=%llu\n",
            g->cpu->pc,g->cpu->msr,(u32)value,(unsigned long long)g->finish_signals,(unsigned long long)g->bytes);
        if(observe_pe(g,DRAIN_PE_WRITE))gcn_pe_write(&g->pe,g->cpu,address,(u32)value,size);return true;
    }
    if (address==0xCC003018u && size==4) {
        if(drain_reason(g,DRAIN_FIFO_RESET)) {
            g->gather_size=0;g->direct_gather=false;
        }
        return true;
    }
    if (address<0xCC008000u || address>=0xCC008020u) return false;
    if (!size || size>8 || !g->renderer) {fail(g);return true;}
    if(trace && size==4 && value==0x45000002u)fprintf(stderr,"[native-pe] request pc=%08X msr=%08X bytes=%llu gather=%u batch=%u pi=%08X..%08X:%08X cp-rptr=%08X\n",
        g->cpu->pc,g->cpu->msr,(unsigned long long)g->bytes,g->gather_size,g->batch_size,
        g->pi[PI_FIFO_BASE],g->pi[PI_FIFO_END],g->pi[PI_FIFO_WPTR],gcn_cp_fifo_read_pointer(&g->cp));
    u8* target=gather_target(g);
    if(g->failed)return true;
    for(u32 i=0;i<size;i++) {
        target[g->gather_size++]=(u8)(value>>((size-1u-i)*8u));
        if(g->gather_size==32u) {
            if(!complete_gather(g))return true;
            if(i+1u<size)target=gather_target(g);
            if(g->failed)return true;
        }
    }
    g->bytes+=size;return true;
}
static bool presented(GcnNativeGraphics* g,u32 address,u32 width,u32 height,u32 stride,u64 generation) {
    g->presented_generation=generation;g->presented_address=address;
    g->presented_width=width;g->presented_height=height;g->presented_stride=stride;return true;
}
static bool owns_rows(GcnNativeGraphics* g,u64 token,u32 offset,u32 row_bytes,u32 rows,u32 stride) {
#if !GCNLLR_RESIDENT_SLICES
    (void)g;(void)token;(void)offset;(void)row_bytes;(void)rows;(void)stride;return true;
#else
    if(!sliced_residency(g))return true;
    if(stride==row_bytes) {row_bytes*=rows;rows=1;}
    for(u32 row=0;row<rows;row++) {
        u32 first,length;const u32 at=offset+row*stride;
        if(!gcn_resident_memory_next_span(g->resident,token,at,row_bytes,&first,&length) ||
           first!=at || length!=row_bytes)return false;
    }
    return true;
#endif
}
static int present_owned_rows(GcnNativeGraphics* g,u32 offset,u32 width,u32 height,u32 stride) {
    if(!g->resident || !g->renderer->present_spans ||
       !(g->renderer->capabilities&GCNLLR_NATIVE_GX_COMPOSED_SCANOUT) ||
       height>576 || (width&1u))return 0;
    GcnllrNativeGxScanoutSpan spans[576];u32 count=0;bool gpu=false;
    const u32 row_bytes=width*2;
    for(u32 row=0;row<height;row++) {
        const u32 at=offset+row*stride;GcnResidentCopy copy;
        u64 token=0;u32 source=at;
        if(gcn_resident_memory_find(g->resident,at,&copy)) {
#if GCNLLR_RESIDENT_SLICES
            u32 first,length;
            if(!gcn_resident_memory_next_span(g->resident,copy.token,at,row_bytes,&first,&length) ||
               first!=at || length!=row_bytes)return 0;
#endif
            const u32 delta=at-copy.destination.offset;
            const u32 column=delta%copy.destination.stride;
            if(column>copy.destination.row_bytes || row_bytes>copy.destination.row_bytes-column)return 0;
            token=copy.token;source=(delta/copy.destination.stride)*copy.destination.row_bytes+column;gpu=true;
        } else if(gcn_resident_memory_owned_range(g->resident,at,row_bytes))return 0;
        const u32 destination=row*row_bytes;
        if((source|destination|row_bytes)&3u)return 0;
        if(count && spans[count-1].token==token &&
           spans[count-1].source_offset+spans[count-1].size==source)spans[count-1].size+=row_bytes;
        else spans[count++]=(GcnllrNativeGxScanoutSpan){token,source,destination,row_bytes};
    }
    return gpu?g->renderer->present_spans(spans,count,width,height):0;
}
bool gcn_native_graphics_service_display(GcnNativeGraphics* g) {
    if (!g->renderer) return false;
    if(g->renderer->capabilities&GCNLLR_NATIVE_GX_COMPLETED_SCANOUT) {
        if(!consume(g) || !submit_batch(g) ||
           (g->renderer->service && !g->renderer->service()))return fail(g);
        return true;
    }
    return drain_reason(g,DRAIN_VI);
}
bool gcn_native_graphics_present(GcnNativeGraphics* g,u32 address,u32 width,u32 height,u32 stride) {
    if (!g->renderer) return false;
    if(!gcn_native_graphics_service_display(g))return false;
    profile_report(g,false);
    const bool same=g->presented_generation==g->xfb_generation && g->presented_address==address &&
        g->presented_width==width && g->presented_height==height && g->presented_stride==stride;
    const u32 offset=address&0x1FFFFFFFu;
    if (!width || !height || (u64)width*2>stride || offset>g->cpu->ram_size ||
        (u64)stride*height>g->cpu->ram_size-offset) return fail(g);
    GcnResidentCopy copy;
    if(g->resident && gcn_resident_memory_find(g->resident,offset,&copy) &&
       copy.destination.offset==offset && copy.destination.row_bytes==(u64)width*2 &&
       copy.destination.rows==height && copy.destination.stride==stride &&
       owns_rows(g,copy.token,offset,width*2,height,stride)) {
        if(same && g->presented_token==copy.token)return true;
        const u64 generation=g->xfb_generation;
        const int shown=g->renderer->present_copy(copy.token,width,height,stride);
        if(shown<0)return fail(g);
        if(shown>0) {
            g->presented_token=copy.token;g->scanout_valid=false;
            return presented(g,address,width,height,stride,generation);
        }
    }
    const int composed=present_owned_rows(g,offset,width,height,stride);
    if(composed<0)return fail(g);
    if(composed>0) {
        g->presented_token=0;g->scanout_valid=false;
        return presented(g,address,width,height,stride,g->xfb_generation);
    }
    if(!gcn_native_graphics_prepare_memory(g,offset,stride*height,false))return false;
    const size_t row_bytes=(size_t)width*2,packed=row_bytes*height;
    if(same && g->scanout_valid) {
        const GcnFramePhase previous=gcn_frame_phase(g->frame_cost,GCN_FRAME_COPY);
        bool equal=true;
        for(u32 row=0;row<height && equal;row++)
            equal=!memcmp(g->scanout_bytes+row*row_bytes,g->cpu->ram+offset+(size_t)row*stride,row_bytes);
        gcn_frame_phase(g->frame_cost,previous);
        if(equal)return true;
    }
    if(g->scanout_capacity<packed) {
        u8* bytes=realloc(g->scanout_bytes,packed);
        if(!bytes)return fail(g);
        g->scanout_bytes=bytes;g->scanout_capacity=packed;
    }
    /* Ordinary CPU/DMA writes do not publish a GX copy generation. Compare
     * the actual active rows before skipping VI, and lend an immutable host
     * snapshot while presentation can service later ordered GPU effects. */
    const GcnFramePhase previous=gcn_frame_phase(g->frame_cost,GCN_FRAME_COPY);
    for(u32 row=0;row<height;row++)
        memcpy(g->scanout_bytes+row*row_bytes,g->cpu->ram+offset+(size_t)row*stride,row_bytes);
    gcn_frame_phase(g->frame_cost,previous);
    const u64 generation=g->xfb_generation;
    if (!g->renderer->present(g->scanout_bytes,width,height,(u32)row_bytes)) return fail(g);
    g->scanout_valid=true;g->presented_token=0;
    return presented(g,address,width,height,stride,generation);
}
void gcn_native_graphics_stop(GcnNativeGraphics* g) {
    if(trace)fprintf(stderr,"[native-gp] bytes=%llu bursts=%llu gather=%u batch=%u distance=%u finish=%llu\n",
        (unsigned long long)g->bytes,(unsigned long long)g->bursts,g->gather_size,g->batch_size,
        gcn_cp_fifo_rw_distance(&g->cp),(unsigned long long)g->finish_signals);
    if (g->renderer) {
        drain_reason(g,DRAIN_STOP);profile_report(g,true);
#if GCNLLR_GX_ONE_COPY
        fprintf(stderr,"[native-gx-ingress] direct-bytes=%llu total-bytes=%llu observed-blocks=%llu reclaimed-blocks=%llu rebinds=%llu\n",
            (unsigned long long)g->direct_bytes,(unsigned long long)g->bytes,(unsigned long long)g->direct_observed_blocks,
            (unsigned long long)g->direct_reclaimed_blocks,(unsigned long long)g->direct_rebinds);
        fprintf(stderr,"[native-cp-breakpoints] arms=%llu control-stops=%llu direct-stops=%llu\n",
            (unsigned long long)g->cp_breakpoint_arms,(unsigned long long)g->cp_control_stops,
            (unsigned long long)g->direct_breakpoints);
        fprintf(stderr,"[native-gx-linked] synchronous=%llu chained=%llu bursts=%llu\n",
            (unsigned long long)g->linked_bursts,(unsigned long long)g->chained_bursts,
            (unsigned long long)g->bursts);
        gcn_gx_fifo_owner_close(&g->direct_fifo,g->cpu->ram,g->resident_pages);
#endif
    }
    if(g->resident) {
        const bool flushed=gcn_resident_memory_flush(g->resident);
        fprintf(stderr,"[gpu-resource-pages] armed=%llu traps=%llu\n",
            (unsigned long long)g->resource_arms,(unsigned long long)g->resource_traps);
        fprintf(stderr,"[native-memory-coverage] rejected-neighbor-ranges=%llu\n",
            (unsigned long long)g->resident_bound_skips);
        const GcnResidentMemoryStats s=gcn_resident_memory_stats(g->resident);
        fprintf(stderr,"[native-xfb-ownership] publications=%llu materializations=%llu discards=%llu evictions=%llu owned=%u failures=%llu\n",
            (unsigned long long)s.publications,(unsigned long long)s.materializations,
            (unsigned long long)s.discards,(unsigned long long)s.evictions,s.owned,
            (unsigned long long)s.callback_failures);
        bool unguarded=true;
        if(g->memory_guards) {
            fprintf(stderr,"[native-xfb-faults] reads=%llu writes=%llu neighboring-page-accesses=%llu\n",
                (unsigned long long)g->guard_reads,(unsigned long long)g->guard_writes,
                (unsigned long long)g->guard_neighbors);
            unguarded=gcn_memory_guards_close(g->memory_guards);
            if(unguarded)g->memory_guards=NULL;
        }
        if(!flushed || !unguarded || !gcn_resident_memory_destroy(g->resident))g->failed=true;
        else {g->resident=NULL;g->resident_bounds=NULL;}
    }
    if(g->renderer) {
        g->renderer->stop();
        if(g->renderer->status) {
            GcnllrNativeGxStatus status={0};g->renderer->status(&status);
            if(status.failed)g->failed=true;
        }
        g->renderer=NULL;
    }
    free(g->scanout_bytes);g->scanout_bytes=NULL;g->scanout_capacity=0;g->scanout_valid=false;
}
