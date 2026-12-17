/* SPDX-License-Identifier: MIT
 * Complete same-process checkpoint composition for the function-native host.
 * The native controller is the only caller; no guest fiber may be running.
 */
extern const GcnllrNativeGxRollbackApi* gcnllr_native_gx_get_rollback_api(u32 abi);
struct GcnFunctionMachineCheckpoint {
    GcnNativeMachine* owner;
    GcnCoreCheckpoint* core;
    GcnSessionInput admitted;
#ifdef GCNLLR_GBA_LINK
    GbaHostCheckpoint* handhelds;
#endif
    GcnFunctionCheckpoint* function;
    const GcnllrNativeGxRollbackApi* renderer;
    void* gpu;
    GcnResidentCheckpoint* resident;
    GcnNativeGraphics graphics;
    u32 controller_overrides,keyboard_mouse_overrides;
    GcnllrKeyboardMouseInput keyboard_mouse[4];
#ifdef GCNLLR_RECOMP_NETPLAY
    GcnllrPad pads[4];
    GcnllrKeyboardMouseInput mouse[4];
    GcnNetplayView view;
    u64 view_field;
    u8 connected_slots,mouse_slots;
    bool overlay;
#endif
};
static bool function_machine_checkpoint_boundary(GcnNativeMachine* m) {
    return m->function_running && m->function_fibers && !m->function_done &&
        gcn_native_fibers_current(m->function_fibers)==gcn_native_fibers_root(m->function_fibers) &&
        !m->failed && !m->quit && !m->domains.active && !m->scheduler.servicing &&
        !m->graphics.materializing && !m->graphics.memory_guards;
}
static void function_machine_checkpoint_close(GcnFunctionMachineCheckpoint* saved) {
    if(!saved)return;
#ifdef GCNLLR_GBA_LINK
    gba_host_checkpoint_close(saved->handhelds);
#endif
    function_checkpoint_close(saved->function);
    if(saved->renderer)saved->renderer->release(saved->gpu);
    gcn_resident_memory_checkpoint_close(saved->resident);
    gcn_gx_fifo_owner_release(&saved->graphics.direct_fifo);
    gcn_core_checkpoint_close(saved->core);free(saved);
}
static bool function_machine_capture_graphics(void* user) {
    GcnFunctionMachineCheckpoint* saved=user;
    GcnNativeMachine* m=saved->owner;
    const u64 graphics_start=gcn_frame_now();
    saved->graphics=m->graphics;
    saved->graphics.direct_fifo=(GcnGxFifoOwner){0};
    if(!gcn_gx_fifo_owner_clone(&saved->graphics.direct_fifo,&m->graphics.direct_fifo) ||
       !saved->renderer->capture(&saved->gpu) ||
       (m->graphics.resident && !(saved->resident=gcn_resident_memory_capture(m->graphics.resident)))) {
        return false;
    }
    m->checkpoint_graphics_ticks+=gcn_frame_now()-graphics_start;
    return true;
}
static GcnFunctionMachineCheckpoint* function_machine_checkpoint_capture(GcnNativeMachine* m) {
    if(!function_machine_checkpoint_boundary(m) || !gcn_native_graphics_drain(&m->graphics))return NULL;
    // The volatile ABI register mirrors are derived from the parked native
    // registers, not from how often the debugger happened to poll. Callee-
    // saved native locals remain owned by their retained continuations.
    function_sync_cpu(&m->function_cpu);
    GcnFunctionMachineCheckpoint* saved=calloc(1,sizeof(*saved));
    if(!saved)return NULL;
    saved->owner=m;
    saved->admitted=m->admitted;
#ifdef GCNLLR_GBA_LINK
    if(m->handheld_in_transfer || (m->handhelds && !(saved->handhelds=gba_host_capture(m->handhelds)))) {
        function_machine_checkpoint_close(saved);
        return NULL;
    }
#endif
    saved->renderer=gcnllr_native_gx_get_rollback_api(GCNLLR_NATIVE_GX_ROLLBACK_ABI);
    // Audio capture joins its HLE writers before RAM/ARAM and device values
    // are copied. Retain the renderer and row map only after those writers
    // can no longer retire/materialize a generation beneath the snapshot.
    if(!saved->renderer || !(saved->core=gcn_core_checkpoint_capture(m,function_machine_capture_graphics,saved))) {
        function_machine_checkpoint_close(saved);return NULL;
    }
    const u64 thread_start=gcn_frame_now();
    if(!(saved->function=function_checkpoint_capture(m))) {
        function_machine_checkpoint_close(saved);return NULL;
    }
    m->checkpoint_thread_ticks+=gcn_frame_now()-thread_start;
    saved->controller_overrides=m->controller_overrides;
#ifdef GCNLLR_NATIVE_DEBUG
    saved->keyboard_mouse_overrides=m->keyboard_mouse_overrides;
    memcpy(saved->keyboard_mouse,m->keyboard_mouse_inputs,sizeof(saved->keyboard_mouse));
#endif
#ifdef GCNLLR_RECOMP_NETPLAY
    memcpy(saved->pads,m->netplay.pads,sizeof(saved->pads));
    memcpy(saved->mouse,m->netplay.mouse,sizeof(saved->mouse));
    saved->view=m->netplay_view;saved->view_field=m->netplay_view_field;
    saved->connected_slots=m->netplay.connected_slots;saved->mouse_slots=m->netplay.mouse_slots;
    saved->overlay=m->netplay_overlay;
#endif
    return saved;
}
static bool function_machine_checkpoint_apply(GcnNativeMachine* m,const GcnFunctionMachineCheckpoint* saved,
                                               const GcnFunctionMachineCheckpoint* current,bool preserve_audio) {
    if(!saved || saved->owner!=m || !function_machine_checkpoint_boundary(m))return false;
#ifdef GCNLLR_RECOMP_LOCAL
    function_local_dirty(m);
#endif
    GcnNativeGraphics* g=&m->graphics;
    const GcnNativeGraphics* from=&saved->graphics;
    GcnGxFifoOwner fifo={0};
    if(!gcn_gx_fifo_owner_clone(&fifo,&from->direct_fifo))return false;
    // Discarding an abandoned FIFO must not publish its bytes over restored
    // RAM. Quiescence/drain precedes the whole transaction.
    gcn_gx_fifo_owner_close(&g->direct_fifo,m->cpu->ram,g->resident_pages);
    g->direct_gather=false;
    if(!gcn_core_checkpoint_restore_from(m,saved->core,current ? current->core:NULL) ||
       (g->resident && !gcn_resident_memory_restore(g->resident,saved->resident)) ||
       !saved->renderer->restore(saved->gpu)) {
        gcn_gx_fifo_owner_release(&fifo);return false;
    }
    memcpy(&g->cp,&from->cp,offsetof(GcnCp,irq));
    memcpy(&g->pe,&from->pe,offsetof(GcnPe,irq));
    memcpy(g->gather,from->gather,sizeof(g->gather));g->gather_size=from->gather_size;
    memcpy(g->batch,from->batch,sizeof(g->batch));g->batch_size=from->batch_size;
    g->direct_fifo=fifo;g->direct_gather=from->direct_gather;
    if(g->resident_pages)gcn_gx_fifo_owner_restore_flags(&g->direct_fifo,g->resident_pages);
    g->publication_pending=from->publication_pending;
    g->elapsed=from->elapsed;g->xfb_generation=from->xfb_generation;
    g->presented_generation=UINT64_MAX;g->presented_token=0;g->scanout_valid=false;
    // HLE audio state can resolve guest memory while rebuilding a ucode.
    // Restore it only after both target RAM and its GPU-owned versions exist.
    if(!gcn_native_audio_restore(m->native_audio,saved->core->audio,saved->core->audio_size) ||
       !function_checkpoint_restore(m,saved->function))return false;
#ifdef GCNLLR_GBA_LINK
    if((m->handhelds || saved->handhelds) && !gba_host_restore(m->handhelds,saved->handhelds))return false;
#endif
    m->admitted=saved->admitted;
    m->input_due=false;
    m->controller_overrides=saved->controller_overrides;
#ifdef GCNLLR_NATIVE_DEBUG
    m->keyboard_mouse_overrides=saved->keyboard_mouse_overrides;
    memcpy(m->keyboard_mouse_inputs,saved->keyboard_mouse,sizeof(saved->keyboard_mouse));
#endif
#ifdef GCNLLR_RECOMP_NETPLAY
    memcpy(m->netplay.pads,saved->pads,sizeof(saved->pads));
    memcpy(m->netplay.mouse,saved->mouse,sizeof(saved->mouse));
    m->netplay_view=saved->view;m->netplay_view_field=saved->view_field;
    m->netplay.connected_slots=saved->connected_slots;m->netplay.mouse_slots=saved->mouse_slots;
    m->netplay_overlay=saved->overlay;
#endif
#ifdef GCNLLR_NATIVE_AUDIO_HOST
    if(!preserve_audio && !gcn_native_audio_host_discontinuity(gcn_native_audio_output_rate(m->native_audio)))return false;
#endif
    return true;
}
/* A borrowed backup must be the complete, still-current sealed boundary.
 * Failure always restores it in full: a rejected apply has unknown effects. */
static bool function_machine_checkpoint_restore_from(GcnNativeMachine* m,const GcnFunctionMachineCheckpoint* saved,
                                                       const GcnFunctionMachineCheckpoint* current,bool preserve_audio) {
    if(!saved || saved->owner!=m || (current && current->owner!=m))return false;
    GcnFunctionMachineCheckpoint* owned=current ? NULL:function_machine_checkpoint_capture(m);
    const GcnFunctionMachineCheckpoint* backup=current ? current:owned;
    if(!backup)return false;
    bool ok=function_machine_checkpoint_apply(m,saved,backup,preserve_audio);
    if(!ok && !function_machine_checkpoint_apply(m,backup,NULL,preserve_audio))m->failed=true;
    function_machine_checkpoint_close(owned);return ok;
}
static bool function_machine_checkpoint_restore(GcnNativeMachine* m,const GcnFunctionMachineCheckpoint* saved,bool preserve_audio) {
    return function_machine_checkpoint_restore_from(m,saved,NULL,preserve_audio);
}
static bool debug_function_snapshot(void* user,u32 slot,bool load,bool release) {
    GcnNativeMachine* m=user;
    if(slot>=4 || !function_machine_checkpoint_boundary(m))return false;
    if(release) {
        function_machine_checkpoint_close(m->function_snapshots[slot]);m->function_snapshots[slot]=NULL;
        return true;
    }
    if(load)return function_machine_checkpoint_restore(m,m->function_snapshots[slot],false);
    GcnFunctionMachineCheckpoint* saved=function_machine_checkpoint_capture(m);
    if(!saved)return false;
    function_machine_checkpoint_close(m->function_snapshots[slot]);m->function_snapshots[slot]=saved;
    return true;
}
