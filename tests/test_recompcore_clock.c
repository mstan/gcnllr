/* SPDX-License-Identifier: MIT */
#include "gcnllr/recompcore_clock.h"
#include "vi/vi.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>

typedef struct { u32 next_poll, polls; } SparsePoll;

static void sparse_poll(void* user, u32 halfline, int field) {
    SparsePoll* poll = user;
    if (halfline == poll->next_poll) {
        ++poll->polls;
        poll->next_poll += 14;
    }
    if (field)
        poll->next_poll = halfline + 10;
}

static void sparse_video_edges(void) {
    GcnVi vi;
    SparsePoll poll = {.next_poll = 10};
    const u64 period = 7722;
    gcn_vi_init(&vi);
    gcn_vi_set_si_poll_hook(&vi, sparse_poll, &poll);
    gcn_vi_set_si_poll_schedule(&vi, &poll.next_poll);
    gcn_vi_tick(period);
    assert(vi.half_line_count == 1 && gcn_vi_deadline_distance(&vi, period) == 10 * period);
    gcn_vi_tick(10 * period);
    assert(vi.half_line_count == 10 && !poll.polls && vi.ticks_last_line_start == 10 * period);
    gcn_vi_tick(11 * period);
    assert(vi.half_line_count == 11 && poll.polls == 1 && vi.ticks_last_line_start == 10 * period);
    gcn_vi_write(&vi, NULL, GCN_VI_BASE + GCN_VI_DI2, GCN_VI_DI_IR_MASK | 7, 2);
    assert(gcn_vi_deadline_distance(&vi, 11 * period) == period);
    gcn_vi_tick(12 * period);
    assert(vi.reg[GCN_VI_DI2 / 2] & GCN_VI_DI_IR_INT);
    gcn_vi_acknowledge_sources(&vi);
    assert(gcn_vi_deadline_distance(&vi, 12 * period) == period);
}

int main(void) {
    GcnNativeClock c;CPUState cpu={0};gcn_native_clock_init(&c);
    gcn_native_clock_write_decrementer(&c,1);
    assert(gcn_native_clock_deadline(&c)==24);
    gcn_native_clock_advance(&c,&cpu,23);
    assert(cpu.timebase==1 && c.decrementer==0 && !c.decrementer_pending);
    assert(gcn_native_clock_deadline(&c)==1);
    gcn_native_clock_advance(&c,&cpu,1);
    assert(cpu.timebase==2 && c.decrementer==0xFFFFFFFF && c.decrementer_pending);
    assert(gcn_native_clock_deadline(&c)==UINT64_MAX);
    cpu.pc=0x81301234;cpu.msr=PPC_MSR_FP;
    assert(!gcn_native_clock_deliver(&c,&cpu));
    cpu.msr|=PPC_MSR_EE;
    assert(gcn_native_clock_deliver(&c,&cpu));
    assert(cpu.pc==0x900 && cpu.srr0==0x81301234 && !(cpu.msr&PPC_MSR_EE));
    cpu.exception=0;
    assert(!gcn_native_clock_deliver(&c,&cpu));
    cpu.timebase=0; /* Architectural TB writes leave DEC's phase intact. */
    gcn_native_clock_write_decrementer(&c,0);
    gcn_native_clock_advance(&c,&cpu,6);assert(!c.decrementer_pending);
    cpu.timebase=0;
    gcn_native_clock_advance(&c,&cpu,6);assert(c.decrementer_pending && cpu.timebase==1);
    gcn_native_clock_write_decrementer(&c,20);assert(!c.decrementer_pending);
    GcnVi vi;gcn_vi_init(&vi);vi.reg[GCN_VI_HTR0_LO/2]=0;
    assert(gcn_vi_deadline_distance(&vi,0)==UINT64_MAX);
    vi.reg[GCN_VI_HTR0_LO/2]=429;vi.reg[GCN_VI_VTR/2]=0xF06;vi.reg[GCN_VI_CLOCK/2]=0;
    vi.reg[GCN_VI_VTO_HI/2]=vi.reg[GCN_VI_VTE_HI/2]=20;
    vi.reg[GCN_VI_VTO_LO/2]=vi.reg[GCN_VI_VTE_LO/2]=21;
    assert(gcn_vi_deadline_distance(&vi,0)==15444);
    gcn_vi_tick(15443);assert(!vi.half_line_count && gcn_vi_deadline_distance(&vi,15443)==1);
    gcn_vi_tick(15444);assert(vi.half_line_count==1 && gcn_vi_deadline_distance(&vi,15444)==15444);
    vi.reg[GCN_VI_CLOCK/2]=1;
    assert(gcn_vi_deadline_distance(&vi,15444)==7722);
    gcn_vi_tick(23166);assert(vi.half_line_count==2 && gcn_vi_deadline_distance(&vi,23166)==7722);
    sparse_video_edges();
    puts("native clock: fractional phase, DEC underflow, masked delivery, real vector and TB independence passed");
    return 0;
}
