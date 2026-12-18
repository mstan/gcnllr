/* SPDX-License-Identifier: MIT */
static u64 handheld_cycle_at(u64 c) {
    return c/486000000u*16777216u + c%486000000u*16777216u/486000000u;
}
static u64 handheld_cycle(const GcnNativeMachine* m) {
    return handheld_cycle_at(m->clock.absolute_cycles);
}
/* SI wire time (si.h) reaches the handheld at the two points of a Joy Bus
 * transfer, each on the console clock of that point: the request (the
 * handheld latches JOY_RECV or samples JOY_TRANS and starts its reply) and
 * the end of its reply (JOYCNT flag and the JOY interrupt). */
_Static_assert(GBA_HOST_TRANSFER_REASONS<=GCN_LINK_REASON_SLOTS &&
               GBA_HOST_TRANSFER_REASONS==GCN_LINK_REASON_NAMES,"link reasons match the handheld ABI");
_Static_assert(GBA_HOST_YIELD_KINDS==7,"stage counters name seven handheld yield kinds");

/* The handheld library reports its stage changes; charge them to the frame
 * ring. Inside a transaction GBA catch-up is LINK_ADVANCE and the protocol
 * is LINK (both fold into DEVICE); in the per-field update they are the
 * HANDHELD_* sub-phases of PRESENT. RETURN leaves the caller to restore. */
static void handheld_stage(void* user,unsigned stage) {
    GcnNativeMachine* m=user;
    GcnFramePhase phase;
    if(m->handheld_in_transfer)
        phase=stage==GBA_HOST_STAGE_ADVANCE ? GCN_FRAME_LINK_ADVANCE : GCN_FRAME_LINK;
    else switch(stage) {
        case GBA_HOST_STAGE_EVENTS: case GBA_HOST_STAGE_DRAW: phase=GCN_FRAME_HANDHELD_DRAW; break;
        case GBA_HOST_STAGE_AUDIO: phase=GCN_FRAME_HANDHELD_AUDIO; break;
        default: phase=GCN_FRAME_HANDHELD_ADVANCE; break;
    }
    if(stage!=GBA_HOST_STAGE_RETURN)gcn_frame_phase(&m->frame_cost,phase);
}

static bool handheld_transfer(void* context,u32 port,u64 cycle,u8* bytes,u32 out_size,u32 in_size,u32* finish) {
    GcnNativeMachine* m=context;
    if(m->frame_cost.phase!=GCN_FRAME_DEVICE)++m->link_events.outside_device;
    const GcnFramePhase previous=gcn_frame_phase(&m->frame_cost,GCN_FRAME_LINK);
    m->handheld_in_transfer=true;
    GbaHostTransfer record;
    memset(&record,0,sizeof(record));
    record.size=sizeof(record);
    int result=gba_host_transfer_begin(m->handhelds,port,handheld_cycle_at(cycle),bytes,out_size,in_size,finish,&record);
    m->handheld_in_transfer=false;
    gcn_frame_phase(&m->frame_cost,previous);
    if(result<0) {m->failed=true;return false;}
    GcnLinkEvent e;
    memset(&e,0,sizeof(e));
    e.field=gcn_vi_get_field_count();e.guest_cycle=cycle;e.gba_cycle=record.gba_cycle;
    e.command=record.command;e.tx=record.tx;e.rx=record.rx;e.result=record.result;e.reason=record.reason;
    e.phase_before=record.phase_before;e.phase_after=record.phase_after;e.halted=record.halted;
    e.rcnt_before=record.rcnt_before;e.rcnt_after=record.rcnt_after;
    e.joycnt_before=record.joycnt_before;e.joycnt_after=record.joycnt_after;
    e.joystat_before=record.joystat_before;e.joystat_after=record.joystat_after;
    e.ie=record.ie;e.if_reg=record.if_reg;e.pc=record.pc;e.cpsr=record.cpsr;
    memcpy(e.out,record.out,sizeof(e.out));memcpy(e.in,record.in,sizeof(e.in));
    gcn_link_transfer(&m->link_events,port,e);
    return result>0;
}

/* SI NOREP latch transitions on handheld ports (peripherals observer). */
static void handheld_norep(void* user,u32 port,u32 kind) {
    GcnNativeMachine* m=user;
    gcn_link_norep(&m->link_events,port,(GcnLinkEventKind)kind,gcn_vi_get_field_count(),m->clock.absolute_cycles);
}

static void handheld_finish(void* context,u32 port,u64 cycle,u32 finish) {
    GcnNativeMachine* m=context;
    const GcnFramePhase previous=gcn_frame_phase(&m->frame_cost,GCN_FRAME_LINK_ADVANCE);
    if(gba_host_transfer_end(m->handhelds,port,handheld_cycle_at(cycle),finish)<0)m->failed=true;
    gcn_frame_phase(&m->frame_cost,previous);
}
static void handheld_field(GcnNativeMachine* m) {
    u16 keys[GCN_SI_CHANNELS]={0};
    for(unsigned i=0;i<GCN_SI_CHANNELS;++i) {
#ifdef GCNLLR_GCMB
        if (!(m->peripherals.devices.ports&(1u<<i))) continue;
#endif
        if(!(m->admitted.connected&(1u<<i)))continue;
        const GcnSessionPad* p=&m->admitted.port[i];
        const u16 b=p->buttons;
        keys[i]=((b&GCN_SI_PAD_A)?1:0) | ((b&GCN_SI_PAD_B)?2:0) |
            ((b&(GCN_SI_PAD_Z|GCN_SI_PAD_X))?4:0) | ((b&GCN_SI_PAD_START)?8:0) |
            ((b&GCN_SI_PAD_RIGHT)||p->stick_x>176?16:0) |
            ((b&GCN_SI_PAD_LEFT)||p->stick_x<80?32:0) |
            ((b&GCN_SI_PAD_UP)||p->stick_y>176?64:0) |
            ((b&GCN_SI_PAD_DOWN)||p->stick_y<80?128:0) |
            ((b&GCN_SI_PAD_R)||p->trigger_r>128?256:0) |
            ((b&GCN_SI_PAD_L)||p->trigger_l>128?512:0);
    }
    const GcnFramePhase previous=gcn_frame_phase(&m->frame_cost,GCN_FRAME_HANDHELD_ADVANCE);
    int outcome=gba_host_update(m->handhelds,handheld_cycle(m),keys);
    gcn_frame_phase(&m->frame_cost,previous);
    if(outcome<0)m->failed=true;
    if(!outcome) {
#ifdef GCNLLR_GBA_ACCESSORY_PORT
        // Unplug at the field boundary. Never expose the handheld input as a pad.
        session_intervention("handheld disconnected");
        const unsigned port=GCNLLR_GBA_ACCESSORY_PORT-1;
        m->blocked_local_ports|=1u<<port;
        m->peripherals.devices=(GcnSiDevices){0};
        gcn_si_set_port(&m->peripherals.si,port,NULL);
        gba_host_destroy(m->handhelds);
        m->handhelds=NULL;
#else
        m->quit=true;
#endif
    }
}

/* Cumulative handheld counters for the frame ring (published as deltas). */
static void handheld_counters(GcnNativeMachine* m,GcnFrameStageCounters* s) {
    if(!m->handhelds)return;
    for(unsigned port=0;port<GCN_LINK_PORTS && port<m->link_events.ports;++port) {
        const GcnLinkPort* l=&m->link_events.port[port];
        GbaHostStatus h;
        memset(&h,0,sizeof(h));
        h.size=sizeof(h);
        if(!gba_host_status(m->handhelds,port,&h))continue;
#define GCN_PORT_COUNTERS(p) \
        s->link_transfers_##p=l->transfers;s->link_failures_##p=l->failures; \
        s->link_norep_latches_##p=l->norep_latches;s->link_norep_reads_##p=l->norep_reads; \
        s->link_norep_clears_##p=l->norep_clears; \
        s->gba_run_until_##p=h.run_until;s->gba_slices_##p=h.slices;s->gba_passes_##p=h.passes; \
        s->gba_cycles_##p=h.cycles;s->gba_frames_##p=h.frames;s->gba_native_frames_##p=h.native_frames; \
        s->gba_presents_##p=h.presents;
        switch(port) {
        case 0: GCN_PORT_COUNTERS(0) break;
        case 1: GCN_PORT_COUNTERS(1) break;
        case 2: GCN_PORT_COUNTERS(2) break;
        default: GCN_PORT_COUNTERS(3) break;
        }
#undef GCN_PORT_COUNTERS
        s->gba_yield_returned+=h.yields[0];s->gba_yield_deadline+=h.yields[1];
        s->gba_yield_unsafe+=h.yields[2];s->gba_yield_instruction+=h.yields[3];
        s->gba_yield_irq_entry+=h.yields[4];s->gba_yield_irq_return+=h.yields[5];
        s->gba_yield_halt+=h.yields[6];
        s->gba_halted_skips+=h.halted_skips;s->gba_halt_wakes+=h.halt_wakes;
        s->gba_gl_frames+=h.gl_frames;s->gba_gl_vram_bytes+=h.gl_vram_bytes;
        s->gba_gl_plane_bytes+=h.gl_plane_bytes;s->gba_gl_draws+=h.gl_draws;
    }
    GbaHostTotals totals;
    memset(&totals,0,sizeof(totals));
    totals.size=sizeof(totals);
    if(gba_host_totals(m->handhelds,&totals)) {
        s->gba_presenter_ns=totals.presenter_ns;
        s->gba_instruction_ticks=totals.instruction_ticks;s->gba_block_boundaries=totals.block_boundaries;
        s->gba_bus_calls=totals.bus_calls;s->gba_device_runs=totals.device_runs;s->gba_scanlines=totals.scanlines;
    }
}

/* One exit line per port; the full record is link-events.json. */
static void handheld_report(GcnNativeMachine* m) {
    if(!m->handhelds)return;
    for(unsigned port=0;port<GCN_LINK_PORTS && port<m->link_events.ports;++port) {
        const GcnLinkPort* l=&m->link_events.port[port];
        GbaHostStatus h;
        memset(&h,0,sizeof(h));
        h.size=sizeof(h);
        if(!gba_host_status(m->handhelds,port,&h))continue;
        fprintf(stderr,"[handheld-link] port=%u transfers=%llu failures=%llu longest_failure_run=%llu episodes=%llu "
            "norep(latch=%llu read=%llu clear=%llu) gba(frames=%llu native=%llu presents=%llu run_until=%llu "
            "slices=%llu passes=%llu cycles=%llu) yields(returned=%llu deadline=%llu unsafe=%llu instruction=%llu "
            "irq_entry=%llu irq_return=%llu halt=%llu) gl(frames=%llu vram_mib=%.3f plane_mib=%.3f draws=%llu)\n",
            port,(unsigned long long)l->transfers,(unsigned long long)l->failures,
            (unsigned long long)l->longest_failure_run,(unsigned long long)l->episode_count,
            (unsigned long long)l->norep_latches,(unsigned long long)l->norep_reads,(unsigned long long)l->norep_clears,
            (unsigned long long)h.frames,(unsigned long long)h.native_frames,(unsigned long long)h.presents,
            (unsigned long long)h.run_until,(unsigned long long)h.slices,(unsigned long long)h.passes,
            (unsigned long long)h.cycles,(unsigned long long)h.yields[0],(unsigned long long)h.yields[1],
            (unsigned long long)h.yields[2],(unsigned long long)h.yields[3],(unsigned long long)h.yields[4],
            (unsigned long long)h.yields[5],(unsigned long long)h.yields[6],(unsigned long long)h.gl_frames,
            h.gl_vram_bytes/1048576.0,h.gl_plane_bytes/1048576.0,(unsigned long long)h.gl_draws);
    }
    if(m->link_events.outside_device)
        fprintf(stderr,"[handheld-link] transfers entered outside device service=%llu\n",
                (unsigned long long)m->link_events.outside_device);
}
