/* SPDX-License-Identifier: MIT
 * Included once by native module glue after its REL resolver declarations.
 * The real host owns verification and write observation. This module reads
 * only its immutable catalog and the host's current owner-thread permission.
 */
#include "gcnllr/native_rel_view.h"
#include <stdio.h>
static const GcnNativeRelView* gcn_rel_code_view;
static BwHostCanSkipFn gcn_rel_saved_can_skip;
static void* gcn_rel_saved_can_skip_user;
static unsigned long long gcn_rel_view_dispatch_hits,gcn_rel_view_dispatch_misses;
static unsigned long long gcn_rel_view_boundary_hits,gcn_rel_view_boundary_misses;

static bool gcn_rel_resolve_here(CPUState* cpu,u32 address,u32* canonical,u32* bias) {
    if(gcn_rel_operands_enabled && gcn_native_rel_view_resolve(
            gcn_rel_code_view,cpu,BW_GUEST_MEM1,address,canonical,bias)) {
        ++gcn_rel_view_dispatch_hits;return true;
    }
    ++gcn_rel_view_dispatch_misses;
    return gcn_rel_resolver && gcn_rel_resolver(gcn_rel_resolver_user,cpu,address,canonical,bias);
}
static bool gcn_rel_view_can_skip(void* user,const CPUState* cpu,u32 address) {
    (void)user;
    const volatile BwHostSkipFast* fast=bw_host_skip_fast;
    u32 canonical,bias;
    /* Only an explicitly address-independent machine boundary may be
     * answered here. Custom/debug observers keep their original callback.
     * Existing direct-call callers retain depth, downcount and return checks. */
    if(bw_direct_enabled && fast && fast->simple && cpu && !cpu->exception &&
       bw_host_sources_dirty && bw_host_decrementer_pending &&
       bw_host_pi_cause && bw_host_pi_mask && bw_host_quiet(cpu) &&
       gcn_rel_operands_enabled && gcn_native_rel_view_resolve(
           gcn_rel_code_view,cpu,BW_GUEST_MEM1,address,&canonical,&bias)) {
        ++gcn_rel_view_boundary_hits;return true;
    }
    ++gcn_rel_view_boundary_misses;
    return gcn_rel_saved_can_skip &&
        gcn_rel_saved_can_skip(gcn_rel_saved_can_skip_user,cpu,address);
}
RECOMP_MODULE_EXPORT u32 gcnllr_rel_view_abi_v1(void) {return GCN_NATIVE_REL_VIEW_ABI;}
RECOMP_MODULE_EXPORT void gcnllr_set_rel_view_v1(const GcnNativeRelView* view,bool inline_boundary) {
    /* Detach before the host reconfigures direct_calls_v3; never capture our
     * own wrapper as its delegate, or retain a view past its owner's life. */
    if(bw_host_can_skip==gcn_rel_view_can_skip) {
        bw_host_can_skip=gcn_rel_saved_can_skip;
        bw_host_can_skip_user=gcn_rel_saved_can_skip_user;
    }
    gcn_rel_code_view=view;
    gcn_rel_saved_can_skip=NULL;gcn_rel_saved_can_skip_user=NULL;
    if(view && inline_boundary && bw_host_can_skip) {
        gcn_rel_saved_can_skip=bw_host_can_skip;
        gcn_rel_saved_can_skip_user=bw_host_can_skip_user;
        bw_host_can_skip=gcn_rel_view_can_skip;
    }
}
RECOMP_MODULE_EXPORT void gcnllr_rel_view_report_v1(void) {
    fprintf(stderr,"[native-rel-view] dispatch-hits=%llu dispatch-misses=%llu boundary-hits=%llu boundary-misses=%llu\n",
        gcn_rel_view_dispatch_hits,gcn_rel_view_dispatch_misses,
        gcn_rel_view_boundary_hits,gcn_rel_view_boundary_misses);
}
