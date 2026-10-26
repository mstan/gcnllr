/* SPDX-License-Identifier: MIT
 * Original portable cursor service, informed by BlueWake's separate cycle
 * credit/device cursor contract (runtime/host/src/main.c, pin99ac007bd734).
 * This does not import its title-specific context or callback interception. */
#include "gcnllr/recompcore_scheduler.h"
#include <string.h>

static bool fail(GcnNativeScheduler* s) {
    if(s && !s->failed){s->failed=true;++s->failures;}
    return false;
}
bool gcn_native_scheduler_init(GcnNativeScheduler* s,GcnNativeSchedulerMode mode,
    uint64_t now,GcnNativeSchedulerAdvance advance,GcnNativeSchedulerDeadline deadline,void* user) {
    if(!s)return false;
    memset(s,0,sizeof(*s));
    if((mode!=GCN_NATIVE_SCHEDULER_IMMEDIATE && mode!=GCN_NATIVE_SCHEDULER_LAGGED) ||
       !advance || !deadline)return fail(s);
    s->cursor=now;s->mode=mode;s->advance=advance;s->deadline=deadline;s->user=user;
    return true;
}
bool gcn_native_scheduler_barrier(GcnNativeScheduler* s,uint64_t now) {
    if(!s || s->failed)return false;
    if(s->servicing || !s->advance || !s->deadline || now<s->cursor)return fail(s);
    if(now==s->cursor)return true;
    s->servicing=true;
    const bool ok=s->advance(s->user,now-s->cursor);
    s->servicing=false;
    /* A nested attempted service can have latched failure even if the outer
     * callback incorrectly returned true. No successful stale-RAM exposure. */
    if(!ok || s->failed)return fail(s);
    s->cursor=now;++s->services;return true;
}
uint64_t gcn_native_scheduler_deadline(const GcnNativeScheduler* s,uint64_t now) {
    if(!s || s->failed || s->servicing || !s->deadline || now<s->cursor)return 1;
    const uint64_t distance=s->deadline(s->user,s->cursor);
    if(distance==UINT64_MAX)return UINT64_MAX;
    const uint64_t lag=now-s->cursor;
    return distance>lag?distance-lag:1;
}
bool gcn_native_scheduler_credit(GcnNativeScheduler* s,uint64_t now) {
    if(!s || s->failed)return false;
    if(s->servicing || !s->advance || !s->deadline || now<s->cursor)return fail(s);
    ++s->credits;
    if(now==s->cursor)return true;
    if(s->mode==GCN_NATIVE_SCHEDULER_IMMEDIATE)return gcn_native_scheduler_barrier(s,now);
    const uint64_t due=s->deadline(s->user,s->cursor);
    if(due!=UINT64_MAX && now-s->cursor>=due)return gcn_native_scheduler_barrier(s,now);
    ++s->deferred;return true;
}
const char* gcn_native_scheduler_identity(const GcnNativeScheduler* s) {
    if(!s || !s->advance || !s->deadline)return "invalid";
    return s->mode==GCN_NATIVE_SCHEDULER_LAGGED?
        "hle-lagged-device-cursor-v1":"immediate-device-advance-v1";
}
