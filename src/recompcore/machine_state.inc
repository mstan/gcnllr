/* SPDX-License-Identifier: MIT
 * Block-native dispatch boundary. CPU pointers, memory hooks, module handles,
 * host output and frame timing instrumentation remain with the live machine.
 * The full checkpoint owner pairs this with the renderer checkpoint.
 */
typedef struct GcnCoreCheckpoint {
    u8 cpu_registers[offsetof(CPUState,external_read)];
    u64 cycles,dispatch_cycles,scheduler_cursor,domains_cursor[4],domains_due[4];
    u64 domain_now,domain_next_due;
    u32 domain_dirty;
    s64 downcount,cycle_budget,cycle_deadline_budget;
    u32 cycle_observation_suffix,cycle_deadline_active;
    GcnNativeClock clocks;
    DolInterrupts interrupts;
    GcnMi mi;
    GcnViState vi;
    GcnFirmwareState firmware;
    GcnNativePeripheralsState peripherals;
    u32 pi[16],spr[1024];
    u8 locked_cache[0x40000];
    u32 bs1_crc;
    bool vi_asserted,bs1_transferred,firmware_gx_edge;
    /* The file container stores these byte ranges as separate chunks. */
    u8* mem1;
    u8* aram;
    u8* audio;
    u32 mem1_size;
    size_t audio_size;
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
    GcnMemoryImage* mem1_image;
    GcnMemoryImage* aram_image;
#endif
} GcnCoreCheckpoint;

static void gcn_core_checkpoint_close(GcnCoreCheckpoint* state) {
    if(!state)return;
    free(state->mem1);
    free(state->aram);
    free(state->audio);
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
    gcn_memory_image_release(state->mem1_image);
    gcn_memory_image_release(state->aram_image);
#endif
    free(state);
}

#ifdef GCNLLR_FUNCTION_NATIVE_CPU
static u64 gcn_core_page_hash(const void* bytes,size_t size) {return XXH3_64bits(bytes,size);}
#endif
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
static bool gcn_core_aram_current(GcnNativeMachine* m,const GcnMemoryImage* image) {
    if(!m->aram_watch)return gcn_memory_image_matches(image,aram_buffer(),ARAM_SIZE);
    if(!gcn_memory_watch_snapshot_dirty_range(m->aram_watch,m->aram_watch_prefix,ARAM_SIZE,
            m->aram_snapshot_dirty,ARAM_SIZE/4096u))return false;
    for(u32 i=0;i<ARAM_SIZE/4096u;++i)if(m->aram_snapshot_dirty[i]) {
        // Protecting unaligned allocation edges would touch allocator-owned
        // bytes. Compare their actual contents instead of skipping them.
        if(i && i+1<ARAM_SIZE/4096u)return false;
        if(!gcn_memory_image_matches_range(image,aram_buffer(),ARAM_SIZE,i*4096u,4096u))return false;
    }
    return true;
}
#endif
#ifdef GCNLLR_RECOMP_LOCAL
#include <SDL3/SDL_mutex.h>
#include <SDL3/SDL_thread.h>

// A single outstanding request, always joined inside the parked checkpoint.
// The worker exclusively owns page references until done. It never accesses
// the live machine, GPU, dirty tracking, or device state.
typedef struct GcnSnapshotWorker {
    SDL_Thread* thread;
    SDL_Semaphore *start,*done;
    const void* ram;
    size_t size;
    const GcnMemoryImage* previous;
    GcnMemoryImage* result;
} GcnSnapshotWorker;

static int SDLCALL snapshot_run(void* user) {
    GcnSnapshotWorker* w=user;
    for(;;) {
        SDL_WaitSemaphore(w->start);
        if(!w->ram)return 0;
        w->result=gcn_memory_image_capture_hashed(w->ram,w->size,w->previous,gcn_core_page_hash);
        SDL_SignalSemaphore(w->done);
    }
}
static void snapshot_worker_close(GcnSnapshotWorker* w) {
    if(!w)return;
    if(w->thread) {
        w->ram=NULL;
        SDL_SignalSemaphore(w->start);
        SDL_WaitThread(w->thread,NULL);
    }
    if(w->done)SDL_DestroySemaphore(w->done);
    if(w->start)SDL_DestroySemaphore(w->start);
    free(w);
}
static GcnSnapshotWorker* snapshot_worker_get(GcnNativeMachine* m) {
    if(m->snapshot_worker_tried)return m->snapshot_worker;
    m->snapshot_worker_tried=true;
    GcnSnapshotWorker* w=calloc(1,sizeof(*w));
    if(!w)return NULL;
    w->start=SDL_CreateSemaphore(0);
    w->done=SDL_CreateSemaphore(0);
    if(w->start && w->done)w->thread=SDL_CreateThread(snapshot_run,"Rollback memory",w);
    if(!w->thread) {snapshot_worker_close(w);return NULL;}
    m->snapshot_worker=w;
    return w;
}
#endif

static GcnCoreCheckpoint* gcn_core_checkpoint_capture(GcnNativeMachine* m,
        bool (*capture_graphics)(void*),void* graphics) {
    if(!m->title_entered || m->failed || m->quit || !m->cpu ||
       !m->aram_live || !aram_buffer() || !m->native_audio ||
       m->domains.active || m->scheduler.servicing)
        return NULL;

    GcnCoreCheckpoint* state=calloc(1,sizeof(*state));
    if(!state)return NULL;

    state->mem1_size=m->cpu->ram_size;
#ifndef GCNLLR_FUNCTION_NATIVE_CPU
    state->mem1=malloc(state->mem1_size);
    state->aram=malloc(ARAM_SIZE);
    if(!state->mem1 || !state->aram) {gcn_core_checkpoint_close(state);return NULL;}
#endif
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
    const u64 device_start=gcn_frame_now();
#endif
    if(
       !gcn_recompcore_firmware_capture(m->firmware,&state->firmware) ||
       !gcn_vi_capture(&m->video,&state->vi) ||
       !gcn_native_audio_capture(m->native_audio,&state->audio,&state->audio_size)) {
        gcn_core_checkpoint_close(state);return NULL;
    }
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
    const u64 resolve_start=gcn_frame_now();
    m->checkpoint_device_ticks+=resolve_start-device_start;
#endif
#ifdef GCNLLR_RECOMP_LOCAL
    if(m->function_local && m->graphics.resident) {
        // The rollback image owns the raw backing bytes AND the immutable
        // renderer copies with their live spans. A save is not a guest read.
        // Publish command bytes as before, without resolving every XFB.
        GcnNativeGraphics* g=&m->graphics;
        g->direct_observed_blocks+=gcn_gx_fifo_owner_observe(&g->direct_fifo,m->cpu->ram,
            g->resident_pages,0,state->mem1_size);
    } else
#endif
    if(!gcn_native_memory_prepare_pointer(m->cpu->ram,state->mem1_size,m->cpu->ram,
                                          state->mem1_size,false)) {
        gcn_core_checkpoint_close(state);
        return NULL;
    }

    memcpy(state->cpu_registers,m->cpu,sizeof(state->cpu_registers));
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
    const u64 memory_start=gcn_frame_now();
    const u64 prior_graphics=m->checkpoint_graphics_ticks;
    m->checkpoint_resolve_ticks+=memory_start-resolve_start;
    if(!m->snapshot_watch_decided) {
        // The embedded module and native/HLE/mod writers share one MEM1 view.
        // Alias mappings and independent guards use the complete scan provider.
        m->snapshot_watch_decided=true;
        if(!m->function_memory.base && !m->graphics.memory_guards) {
            if(!m->memory_watch)m->memory_watch=gcn_memory_watch_open(m->cpu->ram,state->mem1_size);
            m->snapshot_watch=m->memory_watch!=NULL;
        }
        if(!m->graphics.memory_guards && gcn_memory_watch_available()) {
            const uintptr_t base=(uintptr_t)aram_buffer();
            const uintptr_t begin=(base+4095u)&~(uintptr_t)4095u;
            const uintptr_t end=(base+ARAM_SIZE)&~(uintptr_t)4095u;
            m->aram_watch_prefix=(u32)(begin-base);
            m->aram_watch=gcn_memory_watch_open((void*)begin,(u32)(end-begin));
            if(!m->aram_watch) {
                m->snapshot_watch_decided=false;gcn_core_checkpoint_close(state);return NULL;
            }
        }
        fprintf(stderr,"[system-snapshot-memory] MEM1=%s ARAM=%s\n",
            m->snapshot_watch ? "tracked-pages":"complete-scan",
            m->aram_watch ? "tracked-pages+edge-bytes":"complete-scan");
    }
    if(m->snapshot_watch) {
        if(!gcn_memory_watch_snapshot_dirty(m->memory_watch,m->snapshot_dirty,state->mem1_size/4096u)) {
            gcn_core_checkpoint_close(state);return NULL;
        }
        state->mem1_image=gcn_memory_image_capture_dirty(m->cpu->ram,state->mem1_size,
            m->last_mem1_image,gcn_core_page_hash,m->snapshot_dirty,state->mem1_size/4096u);
    } else {
#ifdef GCNLLR_RECOMP_LOCAL
        // FIFO and audio are drained, the guest is parked and the renderer
        // retains its own attachments. Only the raw backing scan can overlap.
        GcnSnapshotWorker* w=m->function_local && capture_graphics && m->graphics.resident &&
            !m->graphics.memory_guards ? snapshot_worker_get(m):NULL;
        if(w) {
            w->ram=m->cpu->ram;w->size=state->mem1_size;w->previous=m->last_mem1_image;
            SDL_SignalSemaphore(w->start);
            const bool ok=capture_graphics(graphics);
            SDL_WaitSemaphore(w->done);
            state->mem1_image=w->result;
            w->result=NULL;w->previous=NULL;w->ram=NULL;
            if(!ok) {gcn_core_checkpoint_close(state);return NULL;}
            ++m->checkpoint_overlaps;
            capture_graphics=NULL;
        } else
#endif
        state->mem1_image=gcn_memory_image_capture_hashed(m->cpu->ram,state->mem1_size,
            m->last_mem1_image,gcn_core_page_hash);
    }
    if(m->aram_watch) {
        if(!gcn_memory_watch_snapshot_dirty_range(m->aram_watch,m->aram_watch_prefix,ARAM_SIZE,
                m->aram_snapshot_dirty,ARAM_SIZE/4096u)) {
            gcn_core_checkpoint_close(state);return NULL;
        }
        state->aram_image=gcn_memory_image_capture_dirty(aram_buffer(),ARAM_SIZE,m->last_aram_image,
            gcn_core_page_hash,m->aram_snapshot_dirty,ARAM_SIZE/4096u);
    } else state->aram_image=gcn_memory_image_capture_hashed(aram_buffer(),ARAM_SIZE,m->last_aram_image,gcn_core_page_hash);
    if(!state->mem1_image || !state->aram_image) {gcn_core_checkpoint_close(state);return NULL;}
    if(m->aram_watch && !gcn_memory_watch_snapshot_commit(m->aram_watch)) {
        gcn_core_checkpoint_close(state);return NULL;
    }
    if(m->snapshot_watch && !gcn_memory_watch_snapshot_commit(m->memory_watch)) {
        gcn_core_checkpoint_close(state);return NULL;
    }
    // Report only exposed memory cost, excluding concurrent graphics time.
    m->checkpoint_memory_ticks+=gcn_frame_now()-memory_start-(m->checkpoint_graphics_ticks-prior_graphics);
    // Fresh images each have one reference. Keep a comparison ancestor even
    // after its containing history slot is evicted or a branch is truncated.
    (void)gcn_memory_image_retain(state->mem1_image);
    (void)gcn_memory_image_retain(state->aram_image);
    gcn_memory_image_release(m->last_mem1_image);m->last_mem1_image=state->mem1_image;
    gcn_memory_image_release(m->last_aram_image);m->last_aram_image=state->aram_image;
#else
    memcpy(state->mem1,m->cpu->ram,state->mem1_size);
    memcpy(state->aram,aram_buffer(),ARAM_SIZE);
#endif
    memcpy(state->locked_cache,m->locked_cache,sizeof(state->locked_cache));
    memcpy(state->pi,m->pi,sizeof(state->pi));
    memcpy(state->spr,m->spr,sizeof(state->spr));
    state->mi=m->mi;
    state->interrupts=m->interrupts;
    state->clocks=m->clock_registers;
    state->cycles=m->clock.absolute_cycles;
    state->dispatch_cycles=m->clock.dispatch_cycles;
    state->scheduler_cursor=m->scheduler.cursor;
    memcpy(state->domains_cursor,m->domains.cursor,sizeof(state->domains_cursor));
    memcpy(state->domains_due,m->domains.due,sizeof(state->domains_due));
    state->domain_now=m->domains.now;
    state->domain_next_due=m->domains.next_due;
    state->domain_dirty=m->domains.dirty;
    state->downcount=m->cpu->downcount;
    state->cycle_budget=m->cpu->cycle_budget;
    state->cycle_observation_suffix=m->cpu->cycle_observation_suffix;
    state->cycle_deadline_active=m->cpu->cycle_deadline_active;
    state->cycle_deadline_budget=m->cpu->cycle_deadline_budget;
    state->vi_asserted=m->vi_asserted;
    state->bs1_crc=m->bs1_crc;
    state->bs1_transferred=m->bs1_transferred;
    state->firmware_gx_edge=m->firmware_gx_edge;
    gcn_native_peripherals_capture(&m->peripherals,&state->peripherals);
    if(capture_graphics && !capture_graphics(graphics)) {
        gcn_core_checkpoint_close(state);return NULL;
    }
    return state;
}

/* Called with both the current checkpoint and target validated and resident
 * GX copies drained. The outer owner restores its backup on rejection. */
static bool gcn_core_checkpoint_prepare(void* user,size_t offset,size_t size) {
#ifdef GCNLLR_RECOMP_LOCAL
    GcnNativeMachine* m=user;
    if(m->function_local && m->graphics.resident) {
        // No guest access occurs until the saved ownership map and renderer
        // handles have both been installed. Resolving the abandoned branch
        // here could overwrite an unchanged backing page outside this delta.
        return gcn_native_module_prepare_write(m->module,(u32)offset,(u32)size) &&
            dma_memory_written(m,(u32)offset,(u32)size);
    }
#endif
    return image_writing(user,(u32)offset,(u32)size) && dma_memory_written(user,(u32)offset,(u32)size);
}
static bool gcn_core_checkpoint_restore_from(GcnNativeMachine* m,const GcnCoreCheckpoint* state,
                                            const GcnCoreCheckpoint* current) {
    if(!state || !m->cpu || m->cpu->ram_size!=state->mem1_size || !m->aram_live ||
       !gcn_recompcore_firmware_restore(m->firmware,&state->firmware) ||
       !gcn_vi_restore(&m->video,&state->vi) ||
       !gcn_native_peripherals_restore(&m->peripherals,&state->peripherals)
#ifndef GCNLLR_FUNCTION_NATIVE_CPU
       || !gcn_native_audio_restore(m->native_audio,state->audio,state->audio_size)
#endif
       )
        return false;
    const u32 size=state->mem1_size;
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
    if(!gcn_memory_image_restore_from(state->mem1_image,current ? current->mem1_image:NULL,
           m->cpu->ram,size,gcn_core_checkpoint_prepare,m,NULL) ||
       !gcn_memory_image_restore_from(state->aram_image,current ? current->aram_image:NULL,
           aram_buffer(),ARAM_SIZE,NULL,NULL,NULL))return false;
    if(m->snapshot_watch) {
        if(!gcn_memory_image_retain(state->mem1_image))return false;
        if(!gcn_memory_watch_snapshot_commit(m->memory_watch)) {
            gcn_memory_image_release(state->mem1_image);return false;
        }
        // Rebase tracking to the restored branch. Subsequent HLE/mod writes
        // stay dirty rather than being compared with an abandoned future.
        gcn_memory_image_release(m->last_mem1_image);m->last_mem1_image=state->mem1_image;
    }
#else
    (void)current;
    if(!gcn_core_checkpoint_prepare(m,0,size))return false;
    memcpy(m->cpu->ram,state->mem1,size);
    memcpy(aram_buffer(),state->aram,ARAM_SIZE);
#endif
#ifdef GCNLLR_FUNCTION_NATIVE_CPU
    if(m->aram_watch && !gcn_memory_watch_snapshot_commit(m->aram_watch))return false;
    if(!gcn_memory_image_retain(state->aram_image))return false;
    gcn_memory_image_release(m->last_aram_image);m->last_aram_image=state->aram_image;
#endif
    memcpy(m->cpu,state->cpu_registers,sizeof(state->cpu_registers));
    memcpy(m->locked_cache,state->locked_cache,sizeof(state->locked_cache));
    memcpy(m->pi,state->pi,sizeof(m->pi));
    memcpy(m->spr,state->spr,sizeof(m->spr));
    m->mi=state->mi;
    m->interrupts=state->interrupts;
    m->clock_registers=state->clocks;
    m->clock.absolute_cycles=state->cycles;
    m->clock.dispatch_cycles=state->dispatch_cycles;
    m->scheduler.cursor=state->scheduler_cursor;
    memcpy(m->domains.cursor,state->domains_cursor,sizeof(state->domains_cursor));
    memcpy(m->domains.due,state->domains_due,sizeof(state->domains_due));
    m->domains.now=state->domain_now;
    m->domains.next_due=state->domain_next_due;
    m->domains.dirty=state->domain_dirty;
    m->cpu->downcount=state->downcount;
    m->cpu->cycle_budget=state->cycle_budget;
    m->cpu->cycle_observation_suffix=state->cycle_observation_suffix;
    m->cpu->cycle_deadline_active=state->cycle_deadline_active;
    m->cpu->cycle_deadline_budget=state->cycle_deadline_budget;
    m->vi_asserted=state->vi_asserted;
    m->bs1_crc=state->bs1_crc;
    m->bs1_transferred=state->bs1_transferred;
    m->firmware_gx_edge=state->firmware_gx_edge;
    m->title_entered=true;
    gcn_native_module_state_loaded(m->module);
    return true;
}

#ifndef GCNLLR_FUNCTION_NATIVE_CPU
static bool gcn_core_checkpoint_restore(GcnNativeMachine* m,const GcnCoreCheckpoint* state) {
    return gcn_core_checkpoint_restore_from(m,state,NULL);
}
typedef struct GcnGraphicsCheckpoint {
    u8 cp[offsetof(GcnCp,irq)],pe[offsetof(GcnPe,irq)];
    u8 gather[sizeof(((GcnNativeGraphics*)0)->gather)];
    u32 gather_size;
    u64 elapsed,xfb_generation;
    void* renderer;
    size_t renderer_size;
} GcnGraphicsCheckpoint;

typedef struct GcnMachineCheckpoint {
    GcnCoreCheckpoint* core;
    GcnGraphicsCheckpoint graphics;
} GcnMachineCheckpoint;

static void gcn_machine_checkpoint_close(const GcnllrNativeGxCheckpointApi* renderer,
                                         GcnMachineCheckpoint* state) {
    if(!state)return;
    gcn_core_checkpoint_close(state->core);
    renderer->release(state->graphics.renderer);
    free(state);
}

static bool gcn_machine_checkpoint_boundary(const GcnNativeMachine* m) {
    const GcnNativeGraphics* g=&m->graphics;
    return m->title_entered && !m->failed && !m->quit && !m->domains.active &&
        !m->scheduler.servicing && g->renderer && !g->resident && !g->direct_gather &&
        !g->failed && !g->materializing;
}

static GcnMachineCheckpoint* gcn_machine_checkpoint_capture(GcnNativeMachine* m,
                                                            const GcnllrNativeGxCheckpointApi* renderer) {
    if(!renderer || !gcn_machine_checkpoint_boundary(m))return NULL;
    GcnNativeGraphics* g=&m->graphics;
    GcnMachineCheckpoint* state=calloc(1,sizeof(*state));
    if(!state)return NULL;
    GcnGraphicsCheckpoint* graphics=&state->graphics;
    if(!gcn_native_graphics_drain(g) ||
       !renderer->capture(&graphics->renderer,&graphics->renderer_size) ||
       !(state->core=gcn_core_checkpoint_capture(m,NULL,NULL))) {
        gcn_machine_checkpoint_close(renderer,state);
        return NULL;
    }
    memcpy(graphics->cp,&g->cp,sizeof(graphics->cp));
    memcpy(graphics->pe,&g->pe,sizeof(graphics->pe));
    memcpy(graphics->gather,g->gather,g->gather_size);
    graphics->gather_size=g->gather_size;
    graphics->elapsed=g->elapsed;
    graphics->xfb_generation=g->xfb_generation;
    return state;
}

static bool gcn_machine_checkpoint_apply(GcnNativeMachine* m,const GcnllrNativeGxCheckpointApi* renderer,
                                         const GcnMachineCheckpoint* state) {
    GcnNativeGraphics* g=&m->graphics;
    const GcnGraphicsCheckpoint* graphics=&state->graphics;
    if(graphics->gather_size>sizeof(g->gather) ||
       !gcn_core_checkpoint_restore(m,state->core) ||
       !renderer->restore(graphics->renderer,graphics->renderer_size))return false;
    memcpy(&g->cp,graphics->cp,sizeof(graphics->cp));
    memcpy(&g->pe,graphics->pe,sizeof(graphics->pe));
    memcpy(g->gather,graphics->gather,graphics->gather_size);
    g->gather_size=graphics->gather_size;
    g->elapsed=graphics->elapsed;
    g->xfb_generation=graphics->xfb_generation;
    g->presented_generation=UINT64_MAX;
    g->presented_token=0;
    g->scanout_valid=false;
    gcn_frame_display_reset(&m->frame_cost);
    return true;
}

static bool gcn_machine_checkpoint_restore(GcnNativeMachine* m,
                                            const GcnllrNativeGxCheckpointApi* renderer,
                                            const GcnMachineCheckpoint* state) {
    if(!state)return false;
    GcnMachineCheckpoint* backup=gcn_machine_checkpoint_capture(m,renderer);
    if(!backup)return false;
    const bool restored=gcn_machine_checkpoint_apply(m,renderer,state);
    if(!restored && !gcn_machine_checkpoint_apply(m,renderer,backup))m->failed=true;
    gcn_machine_checkpoint_close(renderer,backup);
    return restored;
}

/* Reuse BlueWake's bounded tagged container and atomic file replacement. The
 * caller supplies the identity of the executable, module and supporting inputs. */
static bool gcn_machine_checkpoint_save_file(const GcnMachineCheckpoint* state,
                                              const u8 build_id[GCN_CHECKPOINT_BUILD_ID_SIZE],
                                              const char* path) {
    const GcnCoreCheckpoint* core=state->core;
    const GcnGraphicsCheckpoint* graphics=&state->graphics;
    BwStateWriter* writer=bw_state_writer_open(path);
    if(!writer)return false;
    const bool ok=bw_state_write_chunk(writer,"GCN_BUILD_ID",build_id,GCN_CHECKPOINT_BUILD_ID_SIZE) &&
        bw_state_write_chunk(writer,"GCN_CORE",core,offsetof(GcnCoreCheckpoint,mem1)) &&
        bw_state_write_chunk(writer,"GCN_MEM1",core->mem1,core->mem1_size) &&
        bw_state_write_chunk(writer,"GCN_ARAM",core->aram,ARAM_SIZE) &&
        bw_state_write_chunk(writer,"GCN_AUDIO",core->audio,core->audio_size) &&
        bw_state_write_chunk(writer,"GCN_GX",graphics,offsetof(GcnGraphicsCheckpoint,renderer)) &&
        bw_state_write_chunk(writer,"GCN_EFB",graphics->renderer,graphics->renderer_size);
    return bw_state_writer_finish(writer,ok);
}

static bool gcn_machine_checkpoint_load_file(GcnNativeMachine* m,const GcnllrNativeGxCheckpointApi* renderer,
                                              const u8 build_id[GCN_CHECKPOINT_BUILD_ID_SIZE],
                                              const char* path,bool fresh) {
    BwStateReader reader;
    if(!renderer || !m->cpu || (fresh && (m->title_entered || m->clock.absolute_cycles)) ||
       !bw_state_reader_open(&reader,path))return false;
    const BwStateChunk* identity=bw_state_find(&reader,"GCN_BUILD_ID");
    const BwStateChunk* registers=bw_state_find(&reader,"GCN_CORE");
    const BwStateChunk* ram=bw_state_find(&reader,"GCN_MEM1");
    const BwStateChunk* aram=bw_state_find(&reader,"GCN_ARAM");
    const BwStateChunk* audio=bw_state_find(&reader,"GCN_AUDIO");
    const BwStateChunk* graphics=bw_state_find(&reader,"GCN_GX");
    const BwStateChunk* efb=bw_state_find(&reader,"GCN_EFB");
    bool ok=false;
    if(identity && identity->size==GCN_CHECKPOINT_BUILD_ID_SIZE &&
       !memcmp(identity->data,build_id,GCN_CHECKPOINT_BUILD_ID_SIZE) &&
       registers && registers->size==offsetof(GcnCoreCheckpoint,mem1) &&
       ram && ram->size==m->cpu->ram_size && aram && aram->size==ARAM_SIZE &&
       audio && audio->size && graphics && graphics->size==offsetof(GcnGraphicsCheckpoint,renderer) &&
       efb && efb->size) {
        GcnCoreCheckpoint* core=calloc(1,sizeof(*core));
        if(core) {
            GcnMachineCheckpoint state={.core=core};
            memcpy(core,registers->data,(size_t)registers->size);
            memcpy(&state.graphics,graphics->data,(size_t)graphics->size);
            core->mem1=(u8*)ram->data;core->mem1_size=(u32)ram->size;
            core->aram=(u8*)aram->data;
            core->audio=(u8*)audio->data;core->audio_size=(size_t)audio->size;
            state.graphics.renderer=(void*)efb->data;state.graphics.renderer_size=(size_t)efb->size;
            ok=fresh ? gcn_machine_checkpoint_apply(m,renderer,&state) :
                gcn_machine_checkpoint_restore(m,renderer,&state);
            free(core);
        }
    }
    bw_state_reader_close(&reader);
    return ok;
}
#endif
