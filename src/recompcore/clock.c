/* SPDX-License-Identifier: GPL-3.0-or-later
 * Native clock register service, adapted from the maintained cpu_glue.c
 * decrementer floor and the BlueWake guest-clock accumulation. Device time
 * remains cycle_domain.absolute_cycles and cannot be reset by guest TB writes.
 */
#include "gcnllr/recompcore_clock.h"
#include "gc_wii/ppc_clock.h"
#include <string.h>
void gcn_native_clock_init(GcnNativeClock* c) {
    memset(c,0,sizeof(*c));c->decrementer=0xFFFFFFFFu;
}
void gcn_native_clock_advance(GcnNativeClock* c,CPUState* cpu,u64 cycles) {
    const GcWiiPpcClockStep step=gc_wii_ppc_clock_step(
        cpu->timebase,c->decrementer,(u32)c->remainder,cycles);
    c->remainder=step.phase;
    cpu->timebase=step.timebase;
    c->decrementer=step.decrementer;
    if(step.expired){c->decrementer_pending=true;++c->expiries;}
}
bool gcn_native_clock_peek_timebase(const GcnNativeClock* c,const CPUState* cpu,u64* timebase) {
    if(cpu->cycle_deadline_budget<=0)return false;
    const u64 charged=cpu->downcount<0 ? (u64)(-(cpu->downcount+1))+1u:0;
    const u32 suffix=cpu->cycle_observation_suffix;
    const u64 elapsed=charged>suffix ? charged-suffix:0;
    /* The published clock and the dispatch budget share an origin. A pure
     * TB read can include elapsed guest cycles before the next device deadline
     * without running device services. The normal observer handles the boundary. */
    if(elapsed>=(u64)cpu->cycle_deadline_budget)return false;
    *timebase=gc_wii_ppc_clock_step(cpu->timebase,c->decrementer,
                                     (u32)c->remainder,elapsed).timebase;
    return true;
}
void gcn_native_clock_write_decrementer(GcnNativeClock* c,u32 value) {
    c->decrementer=value;
    if (!(value&0x80000000u)) c->decrementer_pending=false;
}
u64 gcn_native_clock_deadline(const GcnNativeClock* c) {
    return c->decrementer_pending ? UINT64_MAX :
        gc_wii_ppc_clock_distance(c->decrementer,(u32)c->remainder);
}
bool gcn_native_clock_deliver(GcnNativeClock* c,CPUState* cpu) {
    if (!c->decrementer_pending || cpu->exception || !(cpu->msr&PPC_MSR_EE)) return false;
    c->decrementer_pending=false;c->deliveries++;
    ppc_take_exception(cpu,0x80u,0x900u,cpu->pc,0);
    return true;
}
