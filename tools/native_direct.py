# SPDX-License-Identifier: MIT
"""Generate direct-call guards from a native module's actual code ranges."""
from __future__ import annotations


def header(ranges):
    ranges=list(ranges)
    previous=0
    for start,end in ranges:
        if start<previous or start&3 or end&3 or not 0x80000000<=start<end<=0x81800000:
            raise ValueError('Expected ordered, disjoint, aligned cached MEM1 code ranges')
        previous=end
    groups=[];i=0
    while i<len(ranges):
        first=i;start,end=ranges[i];stride=end-start;i+=1
        while i<len(ranges) and ranges[i][0]==end and end-start==(i-first)*stride and ranges[i][1]-ranges[i][0]<=stride:
            end=ranges[i][1];i+=1
        groups.append((first,start,end,stride))
    lookups=''.join(f''' if(pc>=0x{start:08X}u && pc<0x{end:08X}u) {{
  const u32 index={index}u+(pc-0x{start:08X}u)/{stride}u;
  return gcn_native_chunk_states[index]==GCN_AOT_VERIFIED || gcn_native_code_cold(c,pc);
 }}
''' for index,start,end,stride in groups)
    return '''/* SPDX-License-Identifier: GPL-3.0-or-later
 * Direct-call structure adapted from pinned BlueWake/cmake/composite/direct_calls.h.
 * Boundary checks use live gcnllr state. Range arithmetic comes
 * from this module's verified descriptors, never from a title name. */
#ifndef GCN_NATIVE_DIRECT_FAST_H
#define GCN_NATIVE_DIRECT_FAST_H
#include "direct_calls.h"
#include "cpu/aot_module.h"
#include "cpu/native_boundary.h"
#if defined(__GNUC__) || defined(__clang__)
#define GCN_NATIVE_INLINE static inline __attribute__((always_inline))
#elif defined(_MSC_VER)
#define GCN_NATIVE_INLINE static __forceinline
#else
#define GCN_NATIVE_INLINE static inline
#endif
extern GcnNativeBoundary gcn_native_boundary;
extern PPCHostCall gcn_native_previous_call;
extern u8 gcn_native_chunk_states[];
bool gcn_native_code_cold(CPUState*,u32);
GCN_NATIVE_INLINE bool gcn_native_code_ready(CPUState*c,u32 pc) {
 if(!c->ram || (pc&3u))return false;
'''+lookups+''' return false;
}
GCN_NATIVE_INLINE bool gcn_native_direct_ready(const CPUState*c,u32 pc) {
 if(!c || bw_direct_depth>=32 || gcn_native_previous_call ||
    gcn_donor_timing.downcount<=-gcn_donor_timing.cycle_budget ||
    !gcn_native_boundary_quiet(&gcn_native_boundary,c))return false;
 return gcn_native_code_ready((CPUState*)c,pc);
}
GCN_NATIVE_INLINE bool gcn_native_call_translated(CPUState*c,u32 pc) {
 if(!gcn_native_direct_ready(c,pc))return false;
 DolRecompFunction fn=dolrecomp_find_original(pc);
 if(!fn)return false;
 c->pc=pc;bw_direct_depth++;
 if(!gcn_donor_service_try(c,pc))fn(c);
 bw_direct_depth--;return true;
}
#define bw_direct_call_ready gcn_native_direct_ready
#define bw_call_translated gcn_native_call_translated
#endif
'''


if __name__=='__main__':
    import argparse,json
    from pathlib import Path
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--ranges',type=Path,required=True)
    p.add_argument('--out',type=Path,required=True)
    a=p.parse_args()
    ranges=[tuple(int(v,0) if isinstance(v,str) else v for v in r)
            for r in json.loads(a.ranges.read_text())]
    a.out.parent.mkdir(parents=True,exist_ok=True)
    a.out.write_text(header(ranges))
