/* SPDX-License-Identifier: MIT
 * Only the generated SDK entry calls this path. A peer's saved stack must
 * still describe a yield at the declared site, not an interrupt or a read. */
#ifdef GCNLLR_IDLE_DATA
typedef struct {
    u32 address,offset,indirect_or_count,nonzero_or_mask,stride;
} IdleCondition;
typedef struct {
    u32 thread,return_pc,count;
    IdleCondition conditions[8];
    u32 disc_reg,disc_offset,disc_mask,disc_value;
} IdlePoller;
#include GCNLLR_IDLE_DATA
#define IDLE_COUNT (sizeof(idle_pollers)/sizeof(idle_pollers[0]))

static bool idle_condition(DrNativeCpu* cpu,const IdleCondition* test) {
    const u8* cell=dr_native_mem1_read_span(cpu,test->address,4);
    if(!cell)return false;
    u32 value=dr_native_read_be(cell,4);
    if(!test->stride) {
        if(test->indirect_or_count) {
            if(value<GC_RAM_BASE || value>UINT32_MAX-test->offset)return false;
            cell=dr_native_mem1_read_span(cpu,value+test->offset,4);
            if(!cell)return false;
            value=dr_native_read_be(cell,4);
        }
        return (value!=0)==test->nonzero_or_mask;
    }
    /* Generation bounds length, stride and element offset. Read only plain
     * MEM1 in chunks of up to 4096 bytes. Never force a GPU readback. */
    const u32 count=test->indirect_or_count,step=4096u/test->stride;
    if(value<GC_RAM_BASE || value-GC_RAM_BASE>=cpu->mem1_size ||
       count*test->stride>cpu->mem1_size-(value-GC_RAM_BASE))return false;
    for(u32 i=0;i<count;i+=step) {
        const u32 n=count-i<step?count-i:step;
        cell=dr_native_mem1_read_span(cpu,value+i*test->stride,n*test->stride);
        if(!cell)return false;
        for(u32 j=0;j<n;j++)
            if(cell[j*test->stride+test->offset]&test->nonzero_or_mask)return false;
    }
    return true;
}

static bool idle_conditions(DrNativeCpu* cpu,unsigned index) {
    const IdlePoller* poller=&idle_pollers[index];
    if(poller->disc_reg) {
        /* The nonvolatile register names the request only at its own yield.
         * Never infer a parked thread's register from a scheduler context. */
        GcnNativeMachine* m=cpu->host;
        const u8* current=dr_native_mem1_read_span(cpu,GC_RAM_BASE+0xe4u,4);
        if(!current || dr_native_read_be(current,4)!=poller->thread ||
           !m->peripherals.read.pending)return false;
        const u32 addr=cpu->nonvolatile_gpr[poller->disc_reg-14];
        if(addr<GC_RAM_BASE || addr>UINT32_MAX-poller->disc_offset)return false;
        const u8* flag=dr_native_mem1_read_span(cpu,addr+poller->disc_offset,2);
        if(!flag || (dr_native_read_be(flag,2)&poller->disc_mask)!=poller->disc_value)return false;
    }
    for(unsigned i=0;i<poller->count;i++)if(!idle_condition(cpu,&poller->conditions[i])) {
        GcnNativeMachine* m=cpu->host;
        ++m->frame_wait[GCN_FRAME_WAIT_PREDICATE+index];
        return false;
    }
    return true;
}

static bool idle_peers(DrNativeCpu* cpu,u32 current,u32 priority) {
    GcnNativeMachine* m=cpu->host;
    if(!idle_queues)return FRAME_WAIT(FOREIGN,false);
    const u32 queue=idle_queues+8u*priority;
    const u8* fifo=dr_native_mem1_read_span(cpu,queue,8);
    if(!fifo)return FRAME_WAIT(BAIL_GUARD,false);
    u32 peer=dr_native_read_be(fifo,4),prev=0;
    for(unsigned n=0;peer && n<IDLE_COUNT;n++) {
        unsigned index=0;
        while(index<IDLE_COUNT && idle_pollers[index].thread!=peer)++index;
        if(index==IDLE_COUNT || peer==current)return FRAME_WAIT(FOREIGN,false);
        const u8* t=dr_native_mem1_read_span(cpu,peer,0x2e8u);
        if(!t || dr_native_read_be(t+0x2c8,2)!=1 || dr_native_read_be(t+0x2cc,4) ||
           dr_native_read_be(t+0x2d0,4)!=priority || dr_native_read_be(t+0x2dc,4)!=queue ||
           dr_native_read_be(t+0x2e4,4)!=prev || dr_native_read_be(t+0x198,4)!=idle_save_return)
            return FRAME_WAIT(PARK,false);
        const u8* select=dr_native_mem1_read_span(cpu,dr_native_read_be(t+4,4),4);
        const u8* yield=select ? dr_native_mem1_read_span(cpu,dr_native_read_be(select,4),8) : NULL;
        if(!yield || dr_native_read_be(yield+4,4)!=idle_yield_return)return FRAME_WAIT(PARK,false);
        const u8* caller=dr_native_mem1_read_span(cpu,dr_native_read_be(yield,4),8);
        if(!caller || dr_native_read_be(caller+4,4)!=idle_pollers[index].return_pc)
            return FRAME_WAIT(PARK,false);
        if(!idle_conditions(cpu,index))return false;
        prev=peer;
        peer=dr_native_read_be(t+0x2e0,4);
    }
    if(peer || !prev || prev!=dr_native_read_be(fifo+4,4))return FRAME_WAIT(PARK,false);
    return true;
}
#endif

static void idle_report(const GcnNativeMachine* m) {
#ifdef GCNLLR_IDLE_DATA
    const char* state="verified";
#elif defined(GCNLLR_IDLE_MISMATCH)
    const char* state="pin-mismatch";
#elif !GCNLLR_NATIVE_SDK
    const char* state="original-sdk";
#else
    const char* state="undeclared";
#endif
    fprintf(stderr,"[idle-pollers] binding=%s solo=%llu group=%llu higher=%llu foreign=%llu "
            "not-parked=%llu pending=%llu pin=%llu",state,
            (unsigned long long)m->frame_wait[GCN_FRAME_WAIT_SOLO],
            (unsigned long long)m->frame_wait[GCN_FRAME_WAIT_GROUP],
            (unsigned long long)m->frame_wait[GCN_FRAME_WAIT_HIGHER],
            (unsigned long long)m->frame_wait[GCN_FRAME_WAIT_FOREIGN],
            (unsigned long long)m->frame_wait[GCN_FRAME_WAIT_PARK],
            (unsigned long long)m->frame_wait[GCN_FRAME_WAIT_PENDING],
            (unsigned long long)m->frame_wait[GCN_FRAME_WAIT_PIN]);
    fprintf(stderr," interrupt=%llu ee-off=%llu not-thread=%llu guard=%llu",
            (unsigned long long)m->frame_wait[GCN_FRAME_WAIT_BAIL_INTERRUPT],
            (unsigned long long)m->frame_wait[GCN_FRAME_WAIT_BAIL_EE_OFF],
            (unsigned long long)m->frame_wait[GCN_FRAME_WAIT_BAIL_NOT_THREAD],
            (unsigned long long)m->frame_wait[GCN_FRAME_WAIT_BAIL_GUARD]);
#ifdef GCNLLR_IDLE_DATA
    fprintf(stderr," digest=%s",idle_binding);
    for(unsigned i=0;i<IDLE_COUNT;i++)fprintf(stderr," predicate%u@%08X=%llu",i,
            idle_pollers[i].return_pc,(unsigned long long)m->frame_wait[GCN_FRAME_WAIT_PREDICATE+i]);
#endif
    fputc('\n',stderr);
}
