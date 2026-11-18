/* SPDX-License-Identifier: GPL-3.0-or-later
 * Native clock register service, adapted from the maintained cpu_glue.c
 * decrementer floor and the BlueWake guest-clock accumulation. Device time
 * remains cycle_domain.absolute_cycles and cannot be reset by guest TB writes.
 */
#include "gcnllr/recompcore_clock.h"
#include <string.h>
void gcn_native_clock_init(GcnNativeClock* c) {
    memset(c,0,sizeof(*c));c->decrementer=0xFFFFFFFFu;
}
void gcn_native_clock_advance(GcnNativeClock* c,CPUState* cpu,u64 cycles) {
    const u64 ticks=cycles/12u+(cycles%12u+c->remainder)/12u;
    c->remainder=(cycles%12u+c->remainder)%12u;
    cpu->timebase+=ticks;
    /* The next positive-to-negative transition is DEC=0 -> FFFFFFFF.
     * This distance also handles a negative value wrapping through positive
     * and arbitrarily large bounded diagnostic advances. */
    if (ticks>=(u64)c->decrementer+1u) {c->decrementer_pending=true;c->expiries++;}
    c->decrementer-=(u32)ticks;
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
    *timebase=cpu->timebase+(elapsed+c->remainder)/12u;
    return true;
}
void gcn_native_clock_write_decrementer(GcnNativeClock* c,u32 value) {
    c->decrementer=value;
    if (!(value&0x80000000u)) c->decrementer_pending=false;
}
u64 gcn_native_clock_deadline(const GcnNativeClock* c) {
    if(c->decrementer_pending || (c->decrementer&0x80000000u))return UINT64_MAX;
    const u64 cycles=((u64)c->decrementer+1u)*12u;
    return cycles>c->remainder?cycles-c->remainder:1u;
}
bool gcn_native_clock_deliver(GcnNativeClock* c,CPUState* cpu) {
    if (!c->decrementer_pending || cpu->exception || !(cpu->msr&PPC_MSR_EE)) return false;
    c->decrementer_pending=false;c->deliveries++;
    ppc_take_exception(cpu,0x80u,0x900u,cpu->pc,0);
    return true;
}
