/* SPDX-License-Identifier: MIT
 * Incremental local correction at the owned function-native input boundary.
 * Network/history/control state is host-owned and never rewound with a guest.
 */
enum { GCN_LOCAL_DEPTH=8, GCN_LOCAL_SNAPSHOTS=GCN_LOCAL_DEPTH+2, GCN_LOCAL_TICK_US=16683 };
extern const u32 dr_native_dol_observed_entry;
typedef struct {
    u32 tick;
    GcnFunctionMachineCheckpoint* state;
} GcnFunctionLocalSlot;
typedef struct {
    u32 tick;
    bool valid;
    RNetInputSample rows[4];
} GcnFunctionLocalRows;
struct GcnFunctionLocal {
    RNetLocalDriver* driver;
    RNetLocalControlConfig startup_budget;
    GcnFunctionLocalSlot slots[GCN_LOCAL_SNAPSHOTS];
    GcnFunctionLocalRows rows[RNET_LOCAL_HISTORY];
    u32 recorded;
    FILE* confirmed;
    RNetLocalControlState estimate;
    bool running;
    bool hold;
    bool hold_pending;
    u32 hold_at;
    u64 saves,loads,digests,save_us,load_us,digest_us;
    u64 max_save_us,max_load_us,max_digest_us;
    u64 capture_us,retire_us,memory_scanned,memory_copied,memory_hashed;
    u32 active_tick,probe_first,probe_last,probe_capture;
    GcnMemoryImage* probe_images[2];
    bool active_replay,probe;
    bool sealed;
    u32 sealed_tick;
    u64 sealed_reuses,replay_ticks;
};
static u64 function_local_now(void* user) {
    const GcnNativeMachine* m=user;
    const u64 now=gcn_frame_now(),frequency=m->frame_cost.ticks_per_second;
    return now/frequency*1000000ull+(now%frequency)*1000000ull/frequency;
}
static u64 function_local_work_now(void* user) {
    const GcnNativeMachine* m=user;
    const u64 now=gcn_frame_now()-m->presentation_wait_ticks;
    const u64 frequency=m->frame_cost.ticks_per_second;
    return now/frequency*1000000ull+(now%frequency)*1000000ull/frequency;
}
static void function_local_dirty(GcnNativeMachine* m) {
    if(m->function_local)m->function_local->sealed=false;
}
static GcnFunctionMachineCheckpoint* function_local_current(GcnNativeMachine* m,bool reuse) {
    GcnFunctionLocal* local=m->function_local;
    if(!local || !local->sealed)return NULL;
    // Between finish_tick and the matching save-before-publish, the guest
    // fibers are parked and device writers have joined. The network worker
    // owns no guest memory. Restore, DMA, graphics writes, history drops and
    // guest resumption invalidate the seal. Check raw RAM before any delta
    // restore, and whenever development controls could have edited RAM.
#ifdef GCNLLR_NATIVE_DEBUG
    if(m->debug)reuse=false;
#endif
    if(m->snapshot_watch) {
        const u32 count=m->cpu->ram_size/4096u;
        if(!gcn_memory_watch_snapshot_dirty(m->memory_watch,m->snapshot_dirty,count)) {
            local->sealed=false;return NULL;
        }
        for(u32 i=0;i<count;++i)if(m->snapshot_dirty[i]) {local->sealed=false;return NULL;}
    }
    for(unsigned i=0;i<GCN_LOCAL_SNAPSHOTS;++i) {
        GcnFunctionLocalSlot* slot=&local->slots[i];
        if(!slot->state || slot->tick!=local->sealed_tick)continue;
        if((!reuse && !m->snapshot_watch &&
            !gcn_memory_image_matches(slot->state->core->mem1_image,m->cpu->ram,m->cpu->ram_size)) ||
           !gcn_core_aram_current(m,slot->state->core->aram_image)) {
            local->sealed=false;return NULL;
        }
        return slot->state;
    }
    return NULL;
}
static int function_local_save(void* user,u32 tick) {
    GcnNativeMachine* m=user;GcnFunctionLocal* local=m->function_local;
    if(local->sealed_tick==tick && function_local_current(m,true)) {++local->sealed_reuses;return 1;}
    const u64 start=function_local_now(m);
    GcnFunctionMachineCheckpoint* state=function_machine_checkpoint_capture(m);
    const u64 captured=function_local_now(m);
    ++local->saves;local->capture_us+=captured-start;
    if(!state) {local->save_us+=captured-start;return 0;}
    local->memory_scanned+=gcn_memory_image_scanned_bytes(state->core->mem1_image)+
        gcn_memory_image_scanned_bytes(state->core->aram_image);
    const u64 copied=gcn_memory_image_copied_bytes(state->core->mem1_image)+
        gcn_memory_image_copied_bytes(state->core->aram_image);
    local->memory_copied+=copied;local->memory_hashed+=copied;
    GcnFunctionLocalSlot* slot=&local->slots[0];
    for(unsigned i=0;i<GCN_LOCAL_SNAPSHOTS;++i) {
        GcnFunctionLocalSlot* candidate=&local->slots[i];
        if(candidate->state && candidate->tick==tick) {slot=candidate;break;}
        if(!candidate->state || (slot->state && candidate->tick<slot->tick))slot=candidate;
    }
    function_machine_checkpoint_close(slot->state);
    *slot=(GcnFunctionLocalSlot){tick,state};
    const u64 end=function_local_now(m),cost=end-start;
    local->retire_us+=end-captured;local->save_us+=cost;
    if(cost>local->max_save_us)local->max_save_us=cost;
    return 1;
}
static int function_local_load(void* user,u32 tick) {
    GcnNativeMachine* m=user;GcnFunctionLocal* local=m->function_local;
    const GcnFunctionMachineCheckpoint* current=function_local_current(m,false);
    local->sealed=false;
    for(unsigned i=0;i<GCN_LOCAL_SNAPSHOTS;++i) {
        const GcnFunctionLocalSlot* slot=&local->slots[i];
        if(!slot->state || slot->tick!=tick)continue;
        const u64 start=function_local_now(m);
        // Suppress host submissions/rate changes before restoring HLE state.
        // Existing speaker PCM belongs to the live host timeline, not RAM.
#ifdef GCNLLR_NATIVE_AUDIO_HOST
        gcn_native_audio_host_replay(true,0);
#endif
        const bool ok=function_machine_checkpoint_restore_from(m,slot->state,current,true);
#ifdef GCNLLR_NATIVE_AUDIO_HOST
        if(!ok)gcn_native_audio_host_replay(false,gcn_native_audio_output_rate(m->native_audio));
#endif
        const u64 cost=function_local_now(m)-start;
        ++local->loads;local->load_us+=cost;if(cost>local->max_load_us)local->max_load_us=cost;
        return ok;
    }
    return 0;
}
static void function_local_drop(void* user,u32 tick) {
    GcnFunctionLocal* local=((GcnNativeMachine*)user)->function_local;
    local->sealed=false;
    for(unsigned i=0;i<GCN_LOCAL_SNAPSHOTS;++i) {
        GcnFunctionLocalSlot* slot=&local->slots[i];
        if(slot->state && slot->tick>tick) {
            function_machine_checkpoint_close(slot->state);*slot=(GcnFunctionLocalSlot){0};
        }
    }
}
static void function_local_neutral(void* user,int seat,RNetInputSample* row) {
    (void)user;(void)seat;
    const GcnllrPad pad=gcn_netplay_neutral_pad();
    memset(row,0,sizeof(*row));row->size=GCN_NETPLAY_ROW_BYTES;row->valid=1;
    (void)gcn_netplay_row_pack(row->bytes,&pad,true,NULL,false);
}
static void function_local_predict(void* user,int seat,u32 tick,
    const RNetInputSample* previous,RNetInputSample* row) {
    (void)seat;(void)tick;
    *row=*previous;
    if(!gcn_netplay_row_predict(row->bytes))((GcnNativeMachine*)user)->failed=true;
}
static void function_local_publish(void* user,u32 tick,const RNetInputSample* rows,int count,int replay) {
    GcnNativeMachine* m=user;
    function_local_dirty(m);
    m->function_local->active_tick=tick;m->function_local->active_replay=replay!=0;
    m->function_timing_probe=m->function_local->probe && tick==m->function_local->probe_capture;
    if(m->function_timing_probe)fprintf(stderr,"[netplay-time-start] tick=%u replay=%u work=%llu committed=%llu deadline=%llu cycles=%llu tb=%llu due=%llu\n",
        tick,(u32)(replay!=0),(unsigned long long)m->function_cpu.work,(unsigned long long)m->function_work,
        (unsigned long long)m->function_cpu.deadline,(unsigned long long)m->clock.absolute_cycles,
        (unsigned long long)m->cpu->timebase,(unsigned long long)m->domains.next_due);
    GcnNetplay* net=&m->netplay;
    net->mouse_slots=net->connected_slots=0;
    GcnSessionInput input=m->admitted;
    for(int i=0;i<count;i++) {
        bool connected=true,mouse=false;
        net->pads[i]=gcn_netplay_neutral_pad();
        net->mouse[i]=(GcnllrKeyboardMouseInput){0};
        if(rows[i].size && (rows[i].size!=GCN_NETPLAY_ROW_BYTES ||
           !gcn_netplay_row_unpack(rows[i].bytes,&net->pads[i],&connected,&net->mouse[i],&mouse))) {
            m->failed=true;return;
        }
        if(connected)net->connected_slots|=1u<<i;
        if(mouse)net->mouse_slots|=1u<<i;
        session_set_port(&input,net->ports[i],connected ? &net->pads[i] : NULL,false);
    }
#ifdef GCNLLR_NETPLAY_FIELD_INPUT
    if(!admit_pads(m,'F',&input))m->failed=true;
#else
    if(!admit_pads(m,'P',&input))m->failed=true;
#endif
    GcnFunctionLocalRows* saved=&m->function_local->rows[tick%RNET_LOCAL_HISTORY];
    saved->tick=tick;saved->valid=true;memcpy(saved->rows,rows,(size_t)count*sizeof(*rows));

}
static void function_local_resim_begin(void* user) {
    GcnNativeMachine* m=user;m->replaying=true;
#ifdef GCNLLR_GBA_LINK
    gba_host_replaying(m->handhelds,true);
#endif
#ifdef GCNLLR_NATIVE_AUDIO_HOST
    // Keep the existing host queue while the guest DSP replays internally.
    gcn_native_audio_host_replay(true,0);
#endif
}
static void function_local_resim_end(void* user) {
    GcnNativeMachine* m=user;m->replaying=false;
#ifdef GCNLLR_GBA_LINK
    gba_host_replaying(m->handhelds,false);
#endif
#ifdef GCNLLR_NATIVE_AUDIO_HOST
    gcn_native_audio_host_replay(false,gcn_native_audio_output_rate(m->native_audio));
#endif
}
static void function_local_probe(GcnNativeMachine* m,u32 tick,const char* name,const void* bytes,size_t size) {
    if(!m->netplay.recording_path)return;
    char path[4096];
    const int n=snprintf(path,sizeof(path),"%s.tick%u-%s.bin",m->netplay.recording_path,tick,name);
    if(n<0 || (size_t)n>=sizeof(path))return;
    FILE* file=fopen(path,"wb");
    if(file) {fwrite(bytes,1,size,file);fclose(file);}
}
static void function_local_probe_memory(GcnNativeMachine* m,const char* name,GcnMemoryImage* image) {
    const size_t size=gcn_memory_image_size(image);
    u8* bytes=size?malloc(size):NULL;
    if(bytes && gcn_memory_image_restore(image,bytes,size))
        function_local_probe(m,m->function_local->probe_capture,name,bytes,size);
    else if(image)fprintf(stderr,"[netplay-digest-probe] deferred %s export failed\n",name);
    free(bytes);gcn_memory_image_release(image);
}
static u32 function_local_digest_checkpoint(GcnNativeMachine* m,const GcnFunctionMachineCheckpoint* saved,bool record) {
    GcnFunctionLocal* local=m->function_local;
    const u64 start=function_local_now(m);
    const GcnCoreCheckpoint* core=saved->core;
    u64 work;
    const DrNativeCpu* native=function_checkpoint_registers(saved->function,&work);
    const u8* audio=core->audio;const size_t audio_size=core->audio_size;
    // One quiesced immutable checkpoint owns both the hash and next snapshot.
    // Process-specific continuations/resource handles never enter the digest.
    u64 hash=XXH3_64bits_withSeed(core->cpu_registers,sizeof(core->cpu_registers),core->cycles);
    const GcnNativePeripheralsState peripherals=core->peripherals;
    if(record && local->probe && local->active_tick>=local->probe_first && local->active_tick<=local->probe_last) {
        if(!gcn_memory_image_matches(core->mem1_image,m->cpu->ram,m->cpu->ram_size) ||
           !gcn_memory_image_matches(core->aram_image,aram_buffer(),ARAM_SIZE)) {
            fprintf(stderr,"[netplay-digest-probe] retained image differs from actual memory at tick=%u\n",local->active_tick);
            m->failed=true;return 0;
        }
        fprintf(stderr,"[netplay-digest-probe] tick=%u replay=%u cycles=%llu fields=%u cpu=%016llx native=%016llx ram=%016llx aram=%016llx audio=%016llx peripherals=%016llx clock=%016llx cp=%016llx pe=%016llx\n",
            local->active_tick,(u32)local->active_replay,
            (unsigned long long)m->clock.absolute_cycles,(u32)gcn_vi_get_field_count(),
            (unsigned long long)XXH3_64bits(m->cpu,offsetof(CPUState,external_read)),
            (unsigned long long)XXH3_64bits(&m->function_cpu,offsetof(DrNativeCpu,gqr)),
            (unsigned long long)XXH3_64bits(m->cpu->ram,m->cpu->ram_size),
            (unsigned long long)XXH3_64bits(aram_buffer(),ARAM_SIZE),
            (unsigned long long)XXH3_64bits(audio,audio_size),
            (unsigned long long)XXH3_64bits(&peripherals,sizeof(peripherals)),
            (unsigned long long)XXH3_64bits(&m->clock_registers,sizeof(m->clock_registers)),
            (unsigned long long)XXH3_64bits(m->graphics.cp.reg,sizeof(m->graphics.cp.reg)),
            (unsigned long long)XXH3_64bits(m->graphics.pe.reg,sizeof(m->graphics.pe.reg)));
        if(local->active_tick==local->probe_capture) {
            // Keep the bytes already hashed. Bulk disk I/O here changes packet
            // arrival/replay timing and can hide the defect being inspected.
            if(!gcn_memory_image_retain(core->mem1_image)) {m->failed=true;return 0;}
            if(!gcn_memory_image_retain(core->aram_image)) {
                gcn_memory_image_release(core->mem1_image);m->failed=true;return 0;
            }
            gcn_memory_image_release(local->probe_images[0]);
            gcn_memory_image_release(local->probe_images[1]);
            local->probe_images[0]=core->mem1_image;local->probe_images[1]=core->aram_image;
            function_local_probe(m,local->active_tick,"cpu",m->cpu,offsetof(CPUState,external_read));
            function_local_probe(m,local->active_tick,"native",&m->function_cpu,offsetof(DrNativeCpu,gqr));
            function_local_probe(m,local->active_tick,"audio",audio,audio_size);
            function_local_probe(m,local->active_tick,"peripherals",&peripherals,sizeof(peripherals));
            function_local_probe(m,local->active_tick,"clock",&m->clock_registers,sizeof(m->clock_registers));
        }
    }
#define GCN_LOCAL_HASH(value) hash=XXH3_64bits_withSeed(&(value),sizeof(value),hash)
    GCN_LOCAL_HASH(native->gpr);GCN_LOCAL_HASH(native->fpr);
    GCN_LOCAL_HASH(native->cr);GCN_LOCAL_HASH(native->lr);
    GCN_LOCAL_HASH(native->ctr);GCN_LOCAL_HASH(native->xer);
    GCN_LOCAL_HASH(native->fpscr);GCN_LOCAL_HASH(work);
    GCN_LOCAL_HASH(peripherals);
#ifdef GCNLLR_GBA_LINK
    const u32 handheld_hash=gba_host_checkpoint_digest(saved->handhelds);
    GCN_LOCAL_HASH(handheld_hash);
#endif
    GCN_LOCAL_HASH(core->clocks);GCN_LOCAL_HASH(core->interrupts);
    GCN_LOCAL_HASH(saved->graphics.cp.reg);GCN_LOCAL_HASH(saved->graphics.pe.reg);
#undef GCN_LOCAL_HASH
    hash=XXH3_64bits_withSeed(audio,audio_size,hash);
    u64 mem1_hash,aram_hash;
    if(!gcn_memory_image_fingerprint(core->mem1_image,&mem1_hash) ||
       !gcn_memory_image_fingerprint(core->aram_image,&aram_hash)) {
        m->failed=true;return 0;
    }
    hash=XXH3_64bits_withSeed(&mem1_hash,sizeof(mem1_hash),hash);
    hash=XXH3_64bits_withSeed(&aram_hash,sizeof(aram_hash),hash);
    if(record && local->probe && local->active_tick>=local->probe_first && local->active_tick<=local->probe_last)
        fprintf(stderr,"[netplay-seal-probe] tick=%u replay=%u digest=%08x work=%llu cpu=%016llx native=%016llx mem1=%016llx aram=%016llx\n",
            local->active_tick,(u32)local->active_replay,(u32)hash^(u32)(hash>>32),(unsigned long long)work,
            (unsigned long long)XXH3_64bits(core->cpu_registers,sizeof(core->cpu_registers)),
            (unsigned long long)XXH3_64bits(native,offsetof(DrNativeCpu,gqr)),
            (unsigned long long)mem1_hash,(unsigned long long)aram_hash);
    if(record) {
        const u64 cost=function_local_now(m)-start;
        ++local->digests;local->digest_us+=cost;if(cost>local->max_digest_us)local->max_digest_us=cost;
        if(local->active_replay && ++local->replay_ticks==1)
            fprintf(stderr,"[netplay-local] first correction tick=%u\n",local->active_tick);
    }
    return (u32)hash^(u32)(hash>>32);
}
static int function_local_finish_tick(void* user,u32 tick,u32* digest,u64* checkpoint_us) {
    GcnNativeMachine* m=user;GcnFunctionLocal* local=m->function_local;
    local->sealed=false;
    if(!services_observe(m,GCN_DOMAIN_ALL))return 0;
    const u64 before=local->save_us;
    if(!function_local_save(m,tick+1))return 0;
    *checkpoint_us=local->save_us-before;
    for(unsigned i=0;i<GCN_LOCAL_SNAPSHOTS;++i) {
        const GcnFunctionLocalSlot* slot=&local->slots[i];
        if(slot->state && slot->tick==tick+1) {
            *digest=function_local_digest_checkpoint(m,slot->state,true);
            if(m->failed)return 0;
            local->sealed=true;local->sealed_tick=tick+1;return 1;
        }
    }
    return 0;
}
static bool function_local_calibrate(GcnNativeMachine* m,RNetLocalControlConfig* budget) {
    GcnFunctionMachineCheckpoint* initial=function_machine_checkpoint_capture(m);
    GcnFunctionMachineCheckpoint* live=NULL;
    GcnFunctionMachineCheckpoint* replay=NULL;
    u64 live_us=0,replay_us=0,setup_us=0,start;
    bool valid=false;
    if(!initial)return false;
#ifdef GCNLLR_NATIVE_AUDIO_HOST
    // Qualification must not enqueue sound which will be executed again after
    // restoring frame zero. The live pass still measures normal presentation.
    gcn_native_audio_host_replay(true,0);
#endif
    start=function_local_work_now(m);
    if(!function_step_boundary(m) || !services_observe(m,GCN_DOMAIN_ALL) ||
       !(live=function_machine_checkpoint_capture(m)))goto done;
    const u32 live_digest=function_local_digest_checkpoint(m,live,false);
    live_us=function_local_work_now(m)-start;
    if(m->failed)goto done;
    start=function_local_work_now(m);
    function_local_resim_begin(m);
    if(!function_machine_checkpoint_restore_from(m,initial,live,true))goto done;
    setup_us=function_local_work_now(m)-start;
    start=function_local_work_now(m);
    if(!function_step_boundary(m) || !services_observe(m,GCN_DOMAIN_ALL) ||
       !(replay=function_machine_checkpoint_capture(m)))goto done;
    const u32 replay_digest=function_local_digest_checkpoint(m,replay,false);
    replay_us=function_local_work_now(m)-start;
    if(live_digest!=replay_digest)
        fprintf(stderr,"[netplay-local] startup divergence live=%08x replay=%08x\n",live_digest,replay_digest);
    // Check actual memory bytes as well as the ordinary complete-state digest.
    // No sampling, input publication, history row or match counters were run.
    valid=!m->failed && live_digest==replay_digest &&
        gcn_memory_image_matches(live->core->mem1_image,m->cpu->ram,m->cpu->ram_size) &&
        gcn_memory_image_matches(live->core->aram_image,aram_buffer(),ARAM_SIZE);
done:
    start=function_local_work_now(m);
    function_local_resim_end(m);
    function_machine_checkpoint_close(live);
    setup_us+=function_local_work_now(m)-start;
    // The calibration's future branch must never become the first match tick.
    const bool restored=function_machine_checkpoint_restore_from(m,initial,valid ? replay:NULL,true) &&
        gcn_memory_image_matches(initial->core->mem1_image,m->cpu->ram,m->cpu->ram_size) &&
        gcn_memory_image_matches(initial->core->aram_image,aram_buffer(),ARAM_SIZE);
    function_machine_checkpoint_close(replay);
    function_machine_checkpoint_close(initial);
    if(!valid || !restored || !live_us || !replay_us || !setup_us ||
       live_us>UINT32_MAX || replay_us>UINT32_MAX || setup_us>UINT32_MAX)return false;
    *budget=(RNetLocalControlConfig){.frame_budget_us=GCN_LOCAL_TICK_US,
        .live_tick_us=(u32)live_us,.replay_tick_us=(u32)replay_us,
        .replay_setup_us=(u32)setup_us};
    return true;
}

static bool function_local_open(GcnNativeMachine* m) {
    if(!function_machine_checkpoint_boundary(m))return false;
    GcnFunctionLocal* local=calloc(1,sizeof(*local));
    if(!local)return false;
    m->function_local=local;
    const char* probe=getenv("GCNLLR_LOCAL_STATE_PROBE");
    const char* range=getenv("GCNLLR_LOCAL_STATE_PROBE_TICKS");
    if(probe && !strcmp(probe,"1"))local->probe=true;
    if(range) {
        unsigned first,last,capture;char trailing;
        if(sscanf(range,"%u:%u:%u%c",&first,&last,&capture,&trailing)==3 && first<=capture && capture<=last) {
            local->probe=true;local->probe_first=first;local->probe_last=last;local->probe_capture=capture;
        } else if(sscanf(range,"%u:%u%c",&first,&last,&trailing)==2 && first<=last) {
            local->probe=true;local->probe_first=first;local->probe_last=last;local->probe_capture=first;
        }
    }
    const RNetLocalConfig config={.session=m->netplay.session,.seats=m->netplay.count,
        .local_seat=m->netplay.local_slot,.row_size=GCN_NETPLAY_ROW_BYTES,
        .delay=(u32)rnet_session_committed_delay(m->netplay.session),
        .rollback_depth=GCN_LOCAL_DEPTH,.tick_us=GCN_LOCAL_TICK_US};
    const RNetLocalHost host={.ctx=m,.save=function_local_save,.load=function_local_load,
        .drop_after=function_local_drop,.publish=function_local_publish,
        .resim_begin=function_local_resim_begin,.resim_end=function_local_resim_end,
        .finish_tick=function_local_finish_tick,.now_us=function_local_now,.work_us=function_local_work_now,
        .predict=function_local_predict,.neutral=function_local_neutral};
    if(!function_local_calibrate(m,&local->startup_budget)) {
        fprintf(stderr,"[netplay-local] startup live/replay qualification failed\n");
        function_local_close(m);return false;
    }
    local->driver=rnet_local_create(&config,&host);
    // The room owns delay and history depth. Keep the estimated replay
    // budget for the report, never silently switch the match to delay-sync.
    if(!local->driver || !rnet_local_control_preview(&local->startup_budget,config.tick_us,
                                                     config.rollback_depth,&local->estimate)) {
        function_local_close(m);return false;
    }
    local->estimate.delay=local->estimate.target_delay=config.delay;
    fprintf(stderr,"[netplay-local-budget] live=%u replay=%u setup=%u delay=%u depth=%u affordable=%u\n",
        local->estimate.live_tick_us,local->estimate.replay_tick_us,
        local->estimate.replay_setup_us,config.delay,config.rollback_depth,local->estimate.rollback_depth);
    if(m->netplay.recording_path) {
        const size_t size=strlen(m->netplay.recording_path)+32;
        char* path=malloc(size);
        if(path) {
            snprintf(path,size,"%s.confirmed-inputs",m->netplay.recording_path);
            local->confirmed=fopen(path,"wb");
            free(path);
        }
        if(!local->confirmed)fprintf(stderr,"[netplay-local] cannot open confirmed input recording\n");
    }
    fprintf(stderr,"[netplay-local] input=32-byte-v1 boundary=%08X tick-us=%u history=%u\n",
        dr_native_dol_observed_entry,config.tick_us,GCN_LOCAL_SNAPSHOTS);
    return true;
}
static void function_local_flush(GcnNativeMachine* m) {
    GcnFunctionLocal* local=m->function_local;
    const u32 confirmed=rnet_local_confirmed(local->driver);
    while(local->recorded<confirmed) {
        const GcnFunctionLocalRows* saved=&local->rows[local->recorded%RNET_LOCAL_HISTORY];
        if(!saved->valid || saved->tick!=local->recorded) {m->failed=true;return;}
        // Consecutive ticks from zero, one versioned 32-byte row per seat.
        // The ordinary diagnostics trace contains the inputs as first seen.
        if(local->confirmed)for(unsigned i=0;i<m->netplay.count;++i) {
            if(fwrite(saved->rows[i].bytes,1,GCN_NETPLAY_ROW_BYTES,local->confirmed)!=GCN_NETPLAY_ROW_BYTES) {
                fprintf(stderr,"[netplay-local] confirmed input recording write failed\n");
                fclose(local->confirmed);local->confirmed=NULL;break;
            }
        }
        ++local->recorded;
    }
}
static bool function_local_complete(GcnNativeMachine* m) {
    GcnFunctionLocal* local=m->function_local;
    if(!local)return true;
    if(local->running && !rnet_local_finish(local->driver))return false;
    local->running=false;
    return true;
}
static bool function_local_admit(GcnNativeMachine* m) {
    if(!m->function_local && !function_local_open(m))return false;
    GcnFunctionLocal* local=m->function_local;
    if(!function_local_complete(m))return false;
    if(local->hold_pending) {
        if(!rnet_local_set_hold(local->driver,local->hold_at))return false;
        local->hold_pending=false;
    }
    while(!m->failed && !m->quit) {
        if(!gcn_netplay_pump(&m->netplay)) {
            if(m->netplay.peer_left)m->quit=true;
            return m->quit;
        }
        const int admission=rnet_local_poll(local->driver);
        if(m->netplay.input_failed)return false;
        function_local_flush(m);
        const char* refusal=rnet_local_refusal(local->driver);
        if(refusal) {fprintf(stderr,"[netplay-local] refused: %s\n",refusal);return false;}
        if(m->failed)return false;
        if(admission) {local->running=true;return true;}
        // Read-only waits leave the completed checkpoint current. Sized host
        // writes and restore invalidate it; raw CPU writes have a dirty oracle.
        netplay_pump_host(m);
#ifdef GCNLLR_NATIVE_DEBUG
        if(m->debug && (gcn_native_debug_paused(m->debug) || gcn_native_debug_quit(m->debug))) {
            function_local_dirty(m);function_debug_pump(&m->function_cpu);
        }
#endif
        gcn_netplay_wait(&m->netplay);
    }
    return m->quit && !m->failed;
}
static void function_local_debug(GcnNativeMachine* m,GcnNativeDebugState* state) {
    if(!m->function_local || !m->function_local->driver)return;
    const RNetLocalDriver* driver=m->function_local->driver;
    state->rollback_active=true;state->rollback_tick=rnet_local_tick(driver);
    state->rollback_confirmed=rnet_local_confirmed(driver);
    state->rollback_desyncs=rnet_local_refusal(driver) ? 1u:0u;
    state->rollback_loads=m->function_local->loads;
    state->rollback_replay_ticks=m->function_local->replay_ticks;
    state->rollback_held=m->function_local->hold &&
        state->rollback_tick>=m->function_local->hold_at &&
        rnet_local_verified(driver)>=m->function_local->hold_at;
}
static bool function_local_hold(void* user,u32 tick) {
    GcnNativeMachine* m=user;GcnFunctionLocal* local=m->function_local;
    if(!local || !local->driver)return false;
    if(!tick) {rnet_local_clear_hold(local->driver);local->hold=local->hold_pending=false;return true;}
    if(tick<rnet_local_tick(local->driver)+(local->running ? 1u:0u))return false;
    // Debug requests can arrive inside an admitted guest tick. Apply the
    // driver's root-only request after that tick finishes, before next poll.
    if(!local->running && !rnet_local_set_hold(local->driver,tick))return false;
    local->hold=true;local->hold_pending=local->running;local->hold_at=tick;return true;
}
static void function_local_close(GcnNativeMachine* m) {
    snapshot_worker_close(m->snapshot_worker);
    m->snapshot_worker=NULL;m->snapshot_worker_tried=false;
    GcnFunctionLocal* local=m->function_local;
    if(!local)return;
    if(local->driver) {
        function_local_flush(m);
        RNetLocalControlState control=local->estimate;
        const bool control_enabled=rnet_local_control_state(local->driver,&control)!=0;
        const double ms=1000.0/m->frame_cost.ticks_per_second;
        fprintf(stderr,"[netplay-checkpoint] total-ms device=%.3f resolve=%.3f memory=%.3f graphics=%.3f threads=%.3f overlaps=%llu\n",
            ms*m->checkpoint_device_ticks,ms*m->checkpoint_resolve_ticks,ms*m->checkpoint_memory_ticks,
            ms*m->checkpoint_graphics_ticks,ms*m->checkpoint_thread_ticks,(unsigned long long)m->checkpoint_overlaps);
        char* report=malloc(65536);
        if(report && rnet_local_report(local->driver,report,65536)) {
            fprintf(stderr,"[netplay-local-report] %s\n",report);
            if(m->netplay.recording_path) {
                const size_t size=strlen(m->netplay.recording_path)+32;
                char* path=malloc(size);
                if(path) {
                    snprintf(path,size,"%s.match.json",m->netplay.recording_path);
                    FILE* file=fopen(path,"wb");
                    if(file) {
                        fputc('{',file);
                        fprintf(file,"\"mode\":\"local\",\"players\":%u,",m->netplay.count);
                        fprintf(file,"\"driver\":%s,\"budget\":{\"enabled\":%s,\"frame_budget_us\":%u,"
                            "\"seed_live_us\":%u,\"seed_replay_us\":%u,\"seed_setup_us\":%u,"
                            "\"live_us\":%u,\"replay_us\":%u,\"setup_us\":%u,\"delay\":%u,\"target_delay\":%u,"
                            "\"affordable_depth\":%u,\"network_valid\":%u,\"one_way_estimate_us\":%u,\"jitter_us\":%u},"
                            "\"host_costs_us\":{\"saves\":%llu,\"save_total\":%llu,\"save_max\":%llu,"
                            "\"loads\":%llu,\"load_total\":%llu,\"load_max\":%llu,\"digests\":%llu,\"digest_total\":%llu,\"digest_max\":%llu,"
                            "\"save_capture_total\":%llu,\"save_retire_total\":%llu},\"memory_images\":{\"scanned_bytes\":%llu,\"copied_bytes\":%llu,\"page_hashed_bytes\":%llu,\"sealed_reuses\":%llu}}\n",
                            report,control_enabled?"true":"false",local->startup_budget.frame_budget_us,
                            local->startup_budget.live_tick_us,local->startup_budget.replay_tick_us,
                            local->startup_budget.replay_setup_us,control.live_tick_us,control.replay_tick_us,
                            control.replay_setup_us,control.delay,control.target_delay,control.rollback_depth,
                            control.network_valid,control.one_way_us,control.jitter_us,
                            (unsigned long long)local->saves,(unsigned long long)local->save_us,
                            (unsigned long long)local->max_save_us,(unsigned long long)local->loads,
                            (unsigned long long)local->load_us,(unsigned long long)local->max_load_us,
                            (unsigned long long)local->digests,(unsigned long long)local->digest_us,
                            (unsigned long long)local->max_digest_us,(unsigned long long)local->capture_us,
                            (unsigned long long)local->retire_us,(unsigned long long)local->memory_scanned,
                            (unsigned long long)local->memory_copied,(unsigned long long)local->memory_hashed,
                            (unsigned long long)local->sealed_reuses);
                        fclose(file);
                    }
                    free(path);
                }
            }
        }
        free(report);
        if(local->confirmed)fclose(local->confirmed);
        fprintf(stderr,"[netplay-local] tick=%u confirmed=%u verified=%u loads=%llu replayed=%llu\n",
            rnet_local_tick(local->driver),rnet_local_confirmed(local->driver),
            rnet_local_verified(local->driver),(unsigned long long)local->loads,
            (unsigned long long)local->replay_ticks);
        rnet_local_destroy(local->driver);
    }
    function_local_probe_memory(m,"ram",local->probe_images[0]);
    function_local_probe_memory(m,"aram",local->probe_images[1]);
    for(unsigned i=0;i<GCN_LOCAL_SNAPSHOTS;++i)function_machine_checkpoint_close(local->slots[i].state);
    free(local);m->function_local=NULL;
}
