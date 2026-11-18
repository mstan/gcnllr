/* SPDX-License-Identifier: MIT
 * Compile with actual scheduler.c, clock.c, BlueWake cycle_domain.c and
 * GXRuntime cpu_exception.c. Device callbacks record observable state; no GPU,
 * DSP, firmware/disc fixture, guest code, host thread or interpreter required. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "gcnllr/recompcore_scheduler.h"
#include "gcnllr/recompcore_clock.h"
#include "cycle_domain.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

typedef struct Fixture {
    CPUState cpu;
    BluewakeCycleDomain domain;
    GcnNativeClock clock;
    GcnNativeScheduler scheduler;
    uint64_t device_time,events[4],delivered[4];
    unsigned count,next,deliveries,advance_calls;
    uint32_t memory_effect;
    bool irq,failed,reenter,reenter_result,reject;
} Fixture;
static bool device_advance(void* user,uint64_t elapsed) {
    Fixture* f=user;++f->advance_calls;
    if(f->reenter) {
        f->reenter=false;
        f->reenter_result=gcn_native_scheduler_barrier(&f->scheduler,f->domain.absolute_cycles);
    }
    if(f->reject)return false;
    f->device_time+=elapsed;
    while(f->next<f->count && f->events[f->next]<=f->device_time) {
        f->delivered[f->deliveries++]=f->events[f->next++];
        f->memory_effect+=0x1234u;f->irq=true;
    }
    return true;
}
static uint64_t device_deadline(void* user,uint64_t cursor) {
    const Fixture* f=user;
    assert(cursor==f->device_time);
    if(f->next==f->count)return UINT64_MAX;
    return f->events[f->next]>cursor?f->events[f->next]-cursor:1u;
}
static void credit(CPUState* cpu,uint64_t cycles,void* user) {
    Fixture* f=user;gcn_native_clock_advance(&f->clock,cpu,cycles);
    if(!gcn_native_scheduler_credit(&f->scheduler,f->domain.absolute_cycles))f->failed=true;
}
static uint64_t deadline(const CPUState* cpu,void* user) {
    Fixture* f=user;
    uint64_t next=gcn_native_scheduler_deadline(&f->scheduler,f->domain.absolute_cycles);
    const uint64_t dec=gcn_native_clock_deadline(&f->clock);if(dec<next)next=dec;
    if(f->failed || ((cpu->msr&PPC_MSR_EE) && (f->irq || f->clock.decrementer_pending)))return 1u;
    return next;
}
static void init(Fixture* f,GcnNativeSchedulerMode mode) {
    memset(f,0,sizeof(*f));
    gcn_native_clock_init(&f->clock);
    f->events[0]=40;f->events[1]=77;f->count=2;
    assert(gcn_native_scheduler_init(&f->scheduler,mode,0,device_advance,device_deadline,f));
    bluewake_cycle_domain_init(&f->domain,16384,credit,deadline,f);
    bluewake_cycle_domain_begin_turn(&f->domain,&f->cpu);
    bluewake_cycle_domain_prepare_dispatch(&f->domain,&f->cpu);
}
static uint64_t observe(Fixture* f,uint32_t suffix) {
    f->cpu.cycle_observation_suffix=suffix;
    return bluewake_cycle_domain_observe(&f->domain,&f->cpu,suffix);
}
static void equal_observable(const Fixture* a,const Fixture* b) {
    assert(!a->failed && !b->failed);
    assert(a->domain.absolute_cycles==b->domain.absolute_cycles);
    assert(a->cpu.timebase==b->cpu.timebase && a->cpu.downcount==b->cpu.downcount);
    assert(a->clock.remainder==b->clock.remainder && a->clock.decrementer==b->clock.decrementer);
    assert(a->clock.decrementer_pending==b->clock.decrementer_pending);
    assert(a->device_time==b->device_time && a->memory_effect==b->memory_effect && a->irq==b->irq);
    assert(a->deliveries==b->deliveries && !memcmp(a->delivered,b->delivered,sizeof(a->delivered)));
}
static void end_turn(Fixture* f) {
    bluewake_cycle_domain_end_turn(&f->domain,&f->cpu);
    assert(gcn_native_scheduler_barrier(&f->scheduler,f->domain.absolute_cycles));
}
static void test_real_cycle_domain(void) {
    static Fixture floor,hle;
    init(&floor,GCN_NATIVE_SCHEDULER_IMMEDIATE);init(&hle,GCN_NATIVE_SCHEDULER_LAGGED);
    assert(!strcmp(gcn_native_scheduler_identity(&hle.scheduler),"hle-lagged-device-cursor-v1"));
    assert(floor.cpu.cycle_budget==40 && hle.cpu.cycle_budget==40);
    /* One precharged block. Each SPR observation must credit only its executed
     * prefix, retain the suffix and produce identical TB/DEC values. */
    floor.cpu.downcount=hle.cpu.downcount=-90;
    assert(observe(&floor,60)==30 && observe(&hle,60)==30);
    assert(floor.cpu.timebase==2 && hle.cpu.timebase==2 && hle.clock.remainder==6);
    assert(hle.cpu.downcount==-60 && hle.cpu.cycle_budget==10 && hle.cpu.cycle_deadline_budget==10);
    assert(floor.advance_calls==1 && hle.advance_calls==0 && hle.scheduler.cursor==0);
    for(unsigned n=0;n<8;n++)assert(!observe(&floor,60) && !observe(&hle,60));
    assert(floor.advance_calls==1 && hle.advance_calls==0);
    assert(observe(&floor,55)==5 && observe(&hle,55)==5);
    assert(hle.cpu.cycle_budget==5 && hle.cpu.downcount==-55 && hle.advance_calls==0);
    /* A deadline reached by an SPR observation drains before the read returns,
     * so the device's memory/IRQ effects cannot be delayed until end-turn. */
    assert(observe(&floor,50)==5 && observe(&hle,50)==5);
    equal_observable(&floor,&hle);
    assert(hle.device_time==40 && hle.irq && hle.memory_effect==0x1234 && hle.delivered[0]==40);
    assert(floor.advance_calls==3 && hle.advance_calls==1);
    assert(observe(&floor,45)==5 && observe(&hle,45)==5);
    /* Actual MMIO boundary: sync the group before observing/acknowledging a
     * register, then rebudget AFTER an access schedules an earlier event. */
    Fixture* pair[]={&floor,&hle};
    for(unsigned i=0;i<2;i++) {
        Fixture* f=pair[i];assert(gcn_native_scheduler_barrier(&f->scheduler,f->domain.absolute_cycles));
        assert(f->device_time==45 && f->memory_effect==0x1234);
        f->irq=false;f->events[1]=47;f->events[2]=77;f->count=3;f->cpu.msr=PPC_MSR_EE;
        bluewake_cycle_domain_rebudget(&f->domain,&f->cpu);
        assert(f->cpu.cycle_budget==2 && f->cpu.cycle_deadline_budget==2);
        /* Guest TB writes do not move monotonic device time. */
        bluewake_cycle_domain_write_timebase(&f->domain,&f->cpu,284,0x11112222);
        assert(f->cpu.timebase==0x11112222 && f->domain.absolute_cycles==45 && f->device_time==45);
    }
    equal_observable(&floor,&hle);
    assert(observe(&floor,43)==2 && observe(&hle,43)==2);
    equal_observable(&floor,&hle);assert(hle.irq && hle.cpu.cycle_budget==1);
    end_turn(&floor);end_turn(&hle);equal_observable(&floor,&hle);
    assert(hle.domain.absolute_cycles==90 && hle.device_time==90 && hle.deliveries==3 && hle.delivered[2]==77);
    /* Architectural delivery is still the real vector operation, not an HLE
     * callback or a guessed thread/context update. */
    ppc_take_exception(&floor.cpu,0x40u,0x500u,0x81234560,0);
    ppc_take_exception(&hle.cpu,0x40u,0x500u,0x81234560,0);
    assert(floor.cpu.pc==hle.cpu.pc && hle.cpu.pc==0x500u);
    assert(floor.cpu.srr0==hle.cpu.srr0 && hle.cpu.srr0==0x81234560 && !(hle.cpu.msr&PPC_MSR_EE));
}
static void test_timebase_peek(void) {
    static Fixture f;
    init(&f,GCN_NATIVE_SCHEDULER_IMMEDIATE);
    gcn_native_clock_advance(&f.clock,&f.cpu,9);
    f.cpu.timebase=0xFFFFFFFFu;
    f.cpu.downcount=-16;
    f.cpu.cycle_observation_suffix=5;
    f.cpu.cycle_deadline_budget=12;

    u64 value=0;
    assert(gcn_native_clock_peek_timebase(&f.clock,&f.cpu,&value) && value==0x100000000ull);
    assert(f.cpu.timebase==0xFFFFFFFFu && f.cpu.downcount==-16 && f.clock.remainder==9);
    assert(f.clock.decrementer==0xFFFFFFFFu && !f.advance_calls);

    f.cpu.cycle_observation_suffix=4;
    assert(!gcn_native_clock_peek_timebase(&f.clock,&f.cpu,&value));

    f.cpu.cycle_observation_suffix=20;
    assert(gcn_native_clock_peek_timebase(&f.clock,&f.cpu,&value) && value==f.cpu.timebase);
}
static void test_decrementer(void) {
    static Fixture floor,hle;
    init(&floor,GCN_NATIVE_SCHEDULER_IMMEDIATE);init(&hle,GCN_NATIVE_SCHEDULER_LAGGED);
    Fixture* pair[]={&floor,&hle};
    for(unsigned i=0;i<2;i++) {
        Fixture* f=pair[i];f->cpu.msr=PPC_MSR_EE;
        gcn_native_clock_write_decrementer(&f->clock,0);bluewake_cycle_domain_rebudget(&f->domain,&f->cpu);
        assert(f->cpu.cycle_budget==12);f->cpu.downcount=-12;end_turn(f);
        assert(f->clock.decrementer_pending && deadline(&f->cpu,f)==1);
        assert(gcn_native_clock_deliver(&f->clock,&f->cpu));assert(f->cpu.pc==0x900u);
    }
    equal_observable(&floor,&hle);
}
static void test_failures_and_no_deadline(void) {
    static Fixture f;
    init(&f,GCN_NATIVE_SCHEDULER_LAGGED);f.count=0;
    assert(gcn_native_scheduler_deadline(&f.scheduler,30)==UINT64_MAX);
    assert(gcn_native_scheduler_credit(&f.scheduler,30) && !f.advance_calls);
    assert(gcn_native_scheduler_barrier(&f.scheduler,30) && f.device_time==30);
    assert(!gcn_native_scheduler_credit(&f.scheduler,29) && f.scheduler.failed && f.scheduler.failures==1);
    assert(!gcn_native_scheduler_barrier(&f.scheduler,30));
    init(&f,GCN_NATIVE_SCHEDULER_LAGGED);f.reject=true;f.domain.absolute_cycles=40;
    assert(!gcn_native_scheduler_credit(&f.scheduler,40) && f.scheduler.failed && f.scheduler.cursor==0);
    assert(!gcn_native_scheduler_barrier(&f.scheduler,40) && f.advance_calls==1);
    init(&f,GCN_NATIVE_SCHEDULER_LAGGED);f.reenter=true;f.domain.absolute_cycles=40;
    assert(!gcn_native_scheduler_credit(&f.scheduler,40) && !f.reenter_result && f.scheduler.failed);
    assert(f.scheduler.services==0 && f.scheduler.cursor==0 && f.scheduler.failures==1);
    assert(!gcn_native_scheduler_init(&f.scheduler,(GcnNativeSchedulerMode)99,0,device_advance,device_deadline,&f));
    assert(gcn_native_scheduler_deadline(&f.scheduler,0)==1);
    assert(!gcn_native_scheduler_barrier(&f.scheduler,0));
}
int main(void) {
    test_real_cycle_domain();test_timebase_peek();test_decrementer();test_failures_and_no_deadline();
    puts("Scheduler prefix/TB/DEC, lag/MMIO/deadline/IRQ, end-turn and failure contracts passed");
    return 0;
}
