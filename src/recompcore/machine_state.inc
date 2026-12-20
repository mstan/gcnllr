/* SPDX-License-Identifier: MIT
 * Published guest dispatch boundary. CPU pointers, memory hooks, module handles,
 * host output and frame timing instrumentation remain with the live machine.
 * The full checkpoint owner pairs this with the renderer checkpoint.
 */
#include <math.h>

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
    u8* cards[2];
    u32 mem1_size;
    size_t audio_size;
} GcnCoreCheckpoint;

static void gcn_core_checkpoint_close(GcnCoreCheckpoint* state) {
    if(!state)return;
    free(state->mem1);
    free(state->aram);
    free(state->audio);
    for(u32 i=0;i<2;i++)free(state->cards[i]);
    free(state);
}

static GcnCoreCheckpoint* gcn_core_checkpoint_capture(GcnNativeMachine* m) {
    if(!m->title_entered || m->failed || m->quit || !m->cpu ||
       !m->aram_live || !aram_buffer() || !m->native_audio ||
       m->domains.active || m->scheduler.servicing)
        return NULL;

    GcnCoreCheckpoint* state=calloc(1,sizeof(*state));
    if(!state)return NULL;

    state->mem1_size=m->cpu->ram_size;
    state->mem1=malloc(state->mem1_size);
    state->aram=malloc(ARAM_SIZE);
    if(!state->mem1 || !state->aram ||
       !gcn_recompcore_firmware_capture(m->firmware,&state->firmware) ||
       !gcn_vi_capture(&m->video,&state->vi) ||
       !gcn_native_audio_capture(m->native_audio,&state->audio,&state->audio_size) ||
       !gcn_native_memory_prepare_pointer(m->cpu->ram,state->mem1_size,m->cpu->ram,
                                          state->mem1_size,false)) {
        gcn_core_checkpoint_close(state);
        return NULL;
    }

    GcnFirmwareMedia media;
    if(!gcn_recompcore_firmware_media(m->firmware,&media)) {
        gcn_core_checkpoint_close(state);return NULL;
    }
    for(u32 i=0;i<2;i++)if(media.card_size[i]) {
        state->cards[i]=malloc(media.card_size[i]);
        if(!state->cards[i]) {gcn_core_checkpoint_close(state);return NULL;}
        memcpy(state->cards[i],media.card[i],media.card_size[i]);
    }
    memcpy(state->cpu_registers,m->cpu,sizeof(state->cpu_registers));
    memcpy(state->mem1,m->cpu->ram,state->mem1_size);
    memcpy(state->aram,aram_buffer(),ARAM_SIZE);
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
    return state;
}

/* Called with both the current checkpoint and target validated and resident
 * GX copies drained. The outer owner restores its backup on rejection. */
static bool gcn_core_checkpoint_restore(GcnNativeMachine* m,const GcnCoreCheckpoint* state) {
    if(!state || !m->cpu || m->cpu->ram_size!=state->mem1_size || !m->aram_live ||
       !gcn_recompcore_firmware_restore(m->firmware,&state->firmware) ||
       !gcn_vi_restore(&m->video,&state->vi) ||
       !gcn_native_peripherals_restore(&m->peripherals,&state->peripherals) ||
       !gcn_native_audio_restore(m->native_audio,state->audio,state->audio_size))
        return false;
    const u32 size=state->mem1_size;
    if(!image_writing(m,0,size) || !dma_memory_written(m,0,size))return false;

    memcpy(m->cpu->ram,state->mem1,size);
    memcpy(aram_buffer(),state->aram,ARAM_SIZE);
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
    begin_title_presentation(m);
    gcn_native_module_state_loaded(m->module);
    return true;
}

typedef struct GcnGraphicsCheckpoint {
    u8 cp[offsetof(GcnCp,irq)],pe[offsetof(GcnPe,irq)];
    u8 gather[sizeof(((GcnNativeGraphics*)0)->gather)];
    GcnUiFifo ui_fifo;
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
        !m->scheduler.servicing && g->renderer &&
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
       (g->resident && !gcn_resident_memory_flush(g->resident)) ||
       !renderer->capture(&graphics->renderer,&graphics->renderer_size) ||
       !(state->core=gcn_core_checkpoint_capture(m))) {
        gcn_machine_checkpoint_close(renderer,state);
        return NULL;
    }
    memcpy(graphics->cp,&g->cp,sizeof(graphics->cp));
    memcpy(graphics->pe,&g->pe,sizeof(graphics->pe));
    /* An uncommitted prefix in the reserved slot belongs to the pipe,
     * not MEM1. Save only those bytes, never a host storage pointer. */
    const u8* prefix=g->direct_gather ? g->direct_fifo.storage+g->direct_fifo.cursor : g->gather;
    memcpy(graphics->gather,prefix,g->gather_size);
    graphics->gather_size=g->gather_size;
    graphics->ui_fifo=g->ui_fifo;
    graphics->elapsed=g->elapsed;
    graphics->xfb_generation=g->xfb_generation;
    return state;
}

static bool gcn_machine_checkpoint_apply(GcnNativeMachine* m,const GcnllrNativeGxCheckpointApi* renderer,
                                         const GcnMachineCheckpoint* state) {
    GcnNativeGraphics* g=&m->graphics;
    const GcnGraphicsCheckpoint* graphics=&state->graphics;
    const GcnUiFifo* q=&graphics->ui_fifo;
    if(q->first>=GCN_UI_FIFO_CAPACITY || q->count>GCN_UI_FIFO_CAPACITY ||
       (!q->count && q->consumed) ||
       (q->count && !g->ui_transform))return false;
    if(q->count) {
        GcnCp cp={0};
        memcpy(&cp,graphics->cp,sizeof(graphics->cp));
        u64 previous=q->consumed;
        for(u32 i=0;i<q->count;++i) {
            const GcnUiFifoChange* change=&q->changes[(q->first+i)%GCN_UI_FIFO_CAPACITY];
            if(change->position<=previous || change->position-q->consumed>gcn_cp_fifo_rw_distance(&cp) ||
               (change->position-q->consumed)%GCN_CP_GATHER_PIPE_SIZE ||
               !isfinite(change->scale) || change->scale<=0.f || !isfinite(change->anchor))return false;
            previous=change->position;
        }
    }
    if(graphics->gather_size>sizeof(g->gather) ||
       !gcn_core_checkpoint_restore(m,state->core) ||
       !renderer->restore(graphics->renderer,graphics->renderer_size))return false;
    memcpy(&g->cp,graphics->cp,sizeof(graphics->cp));
    memcpy(&g->pe,graphics->pe,sizeof(graphics->pe));
    /* Finish a restored prefix via the ordinary burst path. Its saved PI
     * pointer, clock and CP effects are committed only at the 32-byte edge. */
    g->direct_gather=false;
    memcpy(g->gather,graphics->gather,graphics->gather_size);
    g->gather_size=graphics->gather_size;
    g->ui_fifo=graphics->ui_fifo;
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
        (!core->cards[0] || bw_state_write_chunk(writer,"GCN_CARD_A",core->cards[0],core->firmware.card_bytes[0])) &&
        (!core->cards[1] || bw_state_write_chunk(writer,"GCN_CARD_B",core->cards[1],core->firmware.card_bytes[1])) &&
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
            bool cards_ok=true;
            for(u32 i=0;i<2 && cards_ok;i++) {
                const BwStateChunk* card=bw_state_find(&reader,i ? "GCN_CARD_B" : "GCN_CARD_A");
                if(card || core->firmware.card_bytes[i])
                    cards_ok=fresh && card && card->size==core->firmware.card_bytes[i] &&
                        gcn_recompcore_install_volatile_card(m->firmware,i,card->data,(u32)card->size);
            }
            ok=cards_ok && (fresh ? gcn_machine_checkpoint_apply(m,renderer,&state) :
                gcn_machine_checkpoint_restore(m,renderer,&state));
            free(core);
        }
    }
    bw_state_reader_close(&reader);
    return ok;
}
