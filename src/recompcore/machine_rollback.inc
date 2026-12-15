/* SPDX-License-Identifier: MIT */
enum {GCN_ROLLBACK_SNAPSHOTS=16};

typedef struct GcnRollbackSlot {
    u32 tick;
    GcnMachineCheckpoint* state;
} GcnRollbackSlot;

struct GcnRollback {
    RNetRbDriver* driver;
    const GcnllrNativeGxCheckpointApi* renderer;
    GcnRollbackSlot slots[GCN_ROLLBACK_SNAPSHOTS];
    u32 entry;
    int seat,seats,delay;
    bool tick_running;
};

static GcnRollbackSlot* rollback_find(GcnRollback* rollback,u32 tick) {
    for(size_t i=0;i<GCN_ROLLBACK_SNAPSHOTS;i++) {
        GcnRollbackSlot* slot=&rollback->slots[i];
        if(slot->state && slot->tick==tick)return slot;
    }
    return NULL;
}

static int rollback_save(void* user,u32 tick) {
    GcnNativeMachine* m=user;
    GcnRollback* rb=m->rollback;
    GcnRollbackSlot* slot=rollback_find(rb,tick);
    if(!slot) {
        slot=&rb->slots[0];
        for(size_t i=1;i<GCN_ROLLBACK_SNAPSHOTS && slot->state;i++) {
            GcnRollbackSlot* candidate=&rb->slots[i];
            if(!candidate->state || candidate->tick<slot->tick)slot=candidate;
        }
    }
    GcnMachineCheckpoint* state=gcn_machine_checkpoint_capture(m,rb->renderer);
    if(!state)return 0;
    gcn_machine_checkpoint_close(rb->renderer,slot->state);
    *slot=(GcnRollbackSlot){tick,state};
    return 1;
}

static int rollback_load(void* user,u32 tick) {
    GcnNativeMachine* m=user;
    GcnRollbackSlot* slot=rollback_find(m->rollback,tick);
    if(!slot)return 0;
    if(gcn_machine_checkpoint_apply(m,m->rollback->renderer,slot->state))return 1;
    m->failed=true;
    return 0;
}

static int rollback_has(void* user,u32 tick) {
    return rollback_find(((GcnNativeMachine*)user)->rollback,tick)!=NULL;
}

static int rollback_oldest(void* user,u32* oldest) {
    GcnRollback* rb=((GcnNativeMachine*)user)->rollback;
    u32 first=UINT32_MAX;
    for(size_t i=0;i<GCN_ROLLBACK_SNAPSHOTS;i++)
        if(rb->slots[i].state && rb->slots[i].tick<first)first=rb->slots[i].tick;
    if(first==UINT32_MAX)return 0;
    *oldest=first;
    return 1;
}

static void rollback_drop_after(void* user,u32 tick) {
    GcnRollback* rb=((GcnNativeMachine*)user)->rollback;
    for(size_t i=0;i<GCN_ROLLBACK_SNAPSHOTS;i++) {
        GcnRollbackSlot* slot=&rb->slots[i];
        if(slot->state && slot->tick>tick) {
            gcn_machine_checkpoint_close(rb->renderer,slot->state);
            *slot=(GcnRollbackSlot){0};
        }
    }
}

static void rollback_decode(void* user,int seat,const RNetInputSample* in,RNetRbFrame* out) {
    (void)user;(void)seat;
    if(in->size!=8) {
        out->rx=128;out->ry=128;
        return;
    }
    out->buttons=(u16)((u16)in->bytes[0]<<8 | in->bytes[1]);
    out->stick_x=(s8)((int)in->bytes[2]-128);out->stick_y=(s8)((int)in->bytes[3]-128);
    out->rx=in->bytes[4];out->ry=in->bytes[5];
    out->lt=in->bytes[6];out->rt=in->bytes[7];
}

static void rollback_neutral(void* user,int seat,RNetRbFrame* out) {
    (void)user;(void)seat;
    *out=(RNetRbFrame){.rx=128,.ry=128};
}

static void rollback_publish(void* user,u32 tick,const RNetRbFrame* rows,int count,int replay) {
    (void)tick;(void)replay;
    GcnNativeMachine* m=user;
    /* Seats enter through the one admission. Rollback re-simulation runs no
     * session (recording is suspended for rollback matches at start). */
    GcnSessionInput input=m->admitted;
    for(int i=0;i<count;i++) {
        const RNetRbFrame* row=&rows[i];
        const GcnllrPad pad={.buttons=row->buttons,.stick_x=(u8)(row->stick_x+128),
            .stick_y=(u8)(row->stick_y+128),.substick_x=row->rx,.substick_y=row->ry,
            .trigger_l=row->lt,.trigger_r=row->rt};
        session_set_port(&input,m->netplay.ports[i],&pad,false);
    }
    if(!admit_pads(m,'P',&input))m->failed=true;
}

static void rollback_resim_begin(void* user) {
    GcnNativeMachine* m=user;
    m->replaying=true;
    m->frame_cost.display.replaying=1;
#ifdef GCNLLR_NATIVE_AUDIO_HOST
    gcn_native_audio_host_replay(true,0);
#endif
}

static void rollback_resim_end(void* user) {
    GcnNativeMachine* m=user;
    m->replaying=false;
    m->frame_cost.display.replaying=0;
#ifdef GCNLLR_NATIVE_AUDIO_HOST
    gcn_native_audio_host_replay(false,gcn_native_audio_output_rate(m->native_audio));
#endif
}

static void rollback_digest_parts(void* user,RNetRbDigestParts* out) {
    const GcnNativeMachine* m=user;
    GcnNativePeripheralsState peripherals;
    gcn_native_peripherals_capture(&m->peripherals,&peripherals);
    const u64 cpu=XXH3_64bits_withSeed(m->cpu,offsetof(CPUState,external_read),m->clock.absolute_cycles);
    // SI may still hold a pad row beyond this tick. Confirming its digest
    // before comparing the pending row can hide a late input correction.
    out->part[0]=(u32)XXH3_64bits_withSeed(&peripherals,sizeof(peripherals),cpu);
    out->part[1]=(u32)XXH3_64bits(m->cpu->ram,m->cpu->ram_size);
    out->part[2]=(u32)XXH3_64bits(aram_buffer(),ARAM_SIZE);
}

static u32 rollback_digest(void* user) {
    RNetRbDigestParts parts={0};
    rollback_digest_parts(user,&parts);
    return XXH32(parts.part,sizeof(parts.part),0);
}

static u32 rollback_now_ms(void* user) {
    const GcnNativeMachine* m=user;
    const u64 ticks=gcn_frame_now(),frequency=m->frame_cost.ticks_per_second;
    return (u32)(ticks/frequency*1000u+(ticks%frequency)*1000u/frequency);
}

static void rollback_refused(void* user) {
    GcnNativeMachine* m=user;
    m->failed=true;
}

static bool rollback_open(GcnNativeMachine* m,u32 entry) {
    const GcnllrNativeGxCheckpointApi* renderer=gcnllr_native_gx_get_checkpoint_api(GCNLLR_NATIVE_GX_CHECKPOINT_ABI);
    if(!renderer || !gcn_native_module_watch_entry(m->module,entry,NULL,NULL))return false;
    GcnRollback* rb=calloc(1,sizeof(*rb));
    if(!rb)return false;
    rb->driver=rnet_rb_driver_create();
    if(!rb->driver) {free(rb);return false;}
    rb->renderer=renderer;
    rb->entry=entry;
    rb->seat=m->netplay.local_slot;
    rb->seats=m->netplay.count;
    /* Rollback owns pumping, resync and session replacement from here. */
    if(m->netplay.driver) {
        m->netplay.session=rnet_driver_detach(m->netplay.driver);
        m->netplay.driver=NULL;
    }
    rb->delay=rnet_session_committed_delay(m->netplay.session);
    m->rollback=rb;
    const RNetRbDriverConfig config={.session=&m->netplay.session,.local_slot=&rb->seat,
        .slot_count=&rb->seats,.input_delay=&rb->delay,.replay_mode=RNET_RB_REPLAY_INCREMENTAL,
        .part_names={"CPU and devices","MEM1","ARAM"},.snap_depth=GCN_ROLLBACK_SNAPSHOTS,
        .log_prefix="[netplay-rollback]",.exact_pad=1};
    const RNetRbHost host={.ctx=m,.snap_save=rollback_save,.snap_load=rollback_load,
        .snap_has=rollback_has,.snap_oldest=rollback_oldest,.snap_drop_after=rollback_drop_after,
        .publish=rollback_publish,.resim_begin=rollback_resim_begin,.resim_end=rollback_resim_end,
        .digest_master=rollback_digest,.digest_parts=rollback_digest_parts,
        .decode_sample=rollback_decode,.neutral_row=rollback_neutral,.now_ms=rollback_now_ms,
        .request_return_to_lobby=rollback_refused};
    return rnet_rb_driver_start(rb->driver,&config,&host)!=0;
}

static bool rollback_hold(void* user,u32 tick) {
    GcnNativeMachine* m=user;
    if(!m->rollback)return false;
    RNetRbDriver* driver=m->rollback->driver;
    if(!tick) {
        rnet_rb_driver_clear_hold(driver);
        return true;
    }
    if(rnet_rb_driver_sim_tick(driver)>=tick)return false;
    rnet_rb_driver_set_hold(driver,tick);
    return true;
}

static void rollback_debug(GcnNativeMachine* m,GcnNativeDebugState* state) {
    if(!m->rollback)return;
    const RNetRbDriver* driver=m->rollback->driver;
    state->rollback_active=true;
    state->rollback_tick=rnet_rb_driver_sim_tick(driver);
    state->rollback_confirmed=rnet_rb_driver_confirmed_through(driver);
    state->rollback_desyncs=rnet_rb_driver_desync_count(driver);
    state->rollback_held=rnet_rb_driver_hold_settled(driver)!=0;
}

static void rollback_close(GcnNativeMachine* m) {
    GcnRollback* rb=m->rollback;
    if(!rb)return;
    fprintf(stderr,"[netplay-rollback] ticks=%u episodes=%u resimulated=%llu desyncs=%u\n",
        rnet_rb_driver_sim_tick(rb->driver),rnet_rb_driver_episode_count(rb->driver),
        (unsigned long long)rnet_rb_driver_resim_ticks(rb->driver),rnet_rb_driver_desync_count(rb->driver));
    for(size_t i=0;i<GCN_ROLLBACK_SNAPSHOTS;i++)
        gcn_machine_checkpoint_close(rb->renderer,rb->slots[i].state);
    rnet_rb_driver_destroy(rb->driver);
    free(rb);
    m->rollback=NULL;
}

static bool rollback_admit(GcnNativeMachine* m) {
    GcnRollback* rb=m->rollback;
    if(rb->tick_running)rnet_rb_driver_finish_frame(rb->driver);
    rb->tick_running=false;
    netplay_sample_host(&m->netplay);
    while(!m->failed && !m->quit) {
        if(!gcn_netplay_pump(&m->netplay)) {m->failed=true;break;}
        const RNetRbAdmit admission=rnet_rb_driver_poll_admit(rb->driver);
        if(admission!=RNET_RB_ADMIT_STALL && !m->failed) {
            rb->tick_running=true;
            break;
        }
        netplay_pump_host(m);
        gcn_netplay_wait(&m->netplay);
    }
    return rb->tick_running;
}
