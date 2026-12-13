/* SPDX-License-Identifier: MIT */
static u64 handheld_cycle(const GcnNativeMachine* m) {
    const u64 c=m->clock.absolute_cycles;
    return c/486000000u*16777216u + c%486000000u*16777216u/486000000u;
}
static bool handheld_transfer(void* context,u32 port,u8* bytes,u32 out_size,u32 in_size) {
    GcnNativeMachine* m=context;
    int result=gba_host_transfer(m->handhelds,port,handheld_cycle(m),bytes,out_size,in_size);
    if(result<0)m->failed=true;
    return result>0;
}
static void handheld_field(GcnNativeMachine* m) {
    u16 keys[GCN_SI_CHANNELS]={0};
    for(unsigned i=0;i<GCN_SI_CHANNELS;++i) {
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
    int outcome=gba_host_update(m->handhelds,handheld_cycle(m),keys);
    if(outcome<0)m->failed=true;
    if(!outcome)m->quit=true;
}
