# SPDX-License-Identifier: GPL-3.0-or-later
"""Adapt pinned BlueWake direct native chunk calls to verified firmware ranges.

Only the donor's generic call/return transform is used. Game address ranges,
native math addresses and host watch-list discovery are deliberately unused.
The same machine boundary predicate as the dispatcher approves each edge.
"""
import importlib.util
import re
from pathlib import Path
from common import ROOT, digest


class DirectCalls:
    def __init__(self, generated, names):
        path = ROOT / 'third_party/bluewake/scripts/windows/direct_calls.py'
        spec = importlib.util.spec_from_file_location('gcn_ipl_donor_direct_calls', path)
        self.donor = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(self.donor)
        self.ranges = []
        for name in names:
            text = (generated / 'chunks' / name).read_text()
            match = re.search(r'void func_([0-9A-Fa-f]{8})\(CPUState\* ctx\)', text)
            if not match:
                raise ValueError('Missing firmware chunk entry: ' + name)
            table = re.search(r'pc_table_' + match[1] + r'\[(\d+)\]', text)
            if not table:
                raise ValueError('Missing firmware chunk bounds: ' + name)
            self.ranges.append((int(match[1], 16), int(table[1]) * 4))
        self.starts = [first for first, size in self.ranges]
        self.indices = {first: i for i, first in enumerate(self.starts)}
        self.donor.resolve = self.resolve
        self.inputs = {str(path): digest(path), str(Path(__file__)): digest(Path(__file__))}

    def resolve(self, target):
        for first, size in self.ranges:
            # The guest installs its retail apploader here later. Firmware
            # bodies captured before that installation are not callable code.
            if not 0x81200000 <= first < 0x81300000 and first <= target < first + size:
                return target
        return None

    def transform(self, text, name):
        match = re.search(r'void func_([0-9A-Fa-f]{8})\(CPUState\* ctx\)', text)
        result, count = self.donor.transform(text, int(match[1], 16), self.starts,
            self.indices, {0x81300000})
        if count:
            result = result.replace('#include "direct_calls.h"', '#include "module-direct-calls.h"')
            result = result.replace('bw_direct_call_ready', 'gcn_ipl_direct_ready')
            result = result.replace('bw_direct_depth', 'gcn_ipl_direct_depth')
            # Firmware has no mod-variant dispatch table. Each verified source
            # range has one static native function, already declared by generated.h.
            for first, index in self.indices.items():
                result = result.replace(f'bw_chunk_fns[{index}](ctx)', f'func_{first:08X}(ctx)')
            if 'bw_chunk_fns[' in result:
                raise ValueError('Unresolved native firmware direct target: ' + name)
        return result, count


HEADER = '''/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef GCNLLR_MODULE_DIRECT_CALLS_H
#define GCNLLR_MODULE_DIRECT_CALLS_H
extern unsigned gcn_ipl_direct_depth;
bool gcn_ipl_direct_ready(CPUState*,u32);
#endif
'''

RUNTIME = '''
/* Same bounded call/return semantics as the pinned BlueWake direct pipeline.
 * The original owner predicate is retained; no title watch list is substituted. */
unsigned gcn_ipl_direct_depth;
static u64 direct_calls;
bool gcn_ipl_direct_ready(CPUState* cpu,u32 address) {
#if defined(DOLRECOMP_ENABLE_REPLACEMENTS)
    return false; /* Dispatch owns replacement priority in this configuration. */
#endif
    if(cpu!=&bw_guest_cpu || gcn_ipl_direct_depth>=32u || !covered(address) ||
       cpu->host_call || cpu->exception ||
       (cpu->cycle_budget>0 && cpu->downcount<=-cpu->cycle_budget))return false;
    bw_gather_pipe_drain();
    if(cpu->exception || (owner_boundary && owner_boundary(owner,cpu,address)))return false;
    ++direct_calls;return true;
}
#ifdef _WIN32
__declspec(dllexport)
#else
__attribute__((visibility("default")))
#endif
u64 gcnllr_firmware_direct_calls(void) {return direct_calls;}
'''
