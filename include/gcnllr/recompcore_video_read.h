/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_RECOMPCORE_VIDEO_READ_H
#define GCNLLR_RECOMPCORE_VIDEO_READ_H
#include "gcnllr/device_domains.h"
#include "vi/vi.h"
/* VI halfline edges own SI polls, comparators and field callbacks. Retire
 * those events before the read, then expose exact sub-halfline beam time.
 * SI input reads still execute their real RDST/IRQ side effects. Neither
 * VI nor SI reads reschedule a halfline, so no deadline invalidation follows.
 * Writes retain the ordinary full observation and invalidation path. */
static inline bool gcn_native_video_read_ready(GcnDeviceDomains* domains,GcnVi* vi,u64 now) {
    if(!gcn_domains_observe_events(domains,GCN_DOMAIN_VIDEO,now))return false;
    vi->now_cycles=now;
    return true;
}
#endif
