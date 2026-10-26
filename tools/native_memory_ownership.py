# SPDX-License-Identifier: MIT
"""Prepare private, pinned CPU memory-observation header overlays."""
from __future__ import annotations
import argparse
import hashlib
import json
from pathlib import Path
import re

PINNED_SOURCE_SHA256={
    'cpu.h':'90314a7ac5a11d9d83d8035254d9916fdaf81078320b48e4b27000a2331ea0bb',
    'gather_pipe.h':'3c5f25ad57b185af4cdd888391833772a6ef4081aeb17a41e1a6c82c0afc21ea',
    'inline_gpr.h':'74ac2703fd17fdba7081b7685f883b14966bdbabbc125728eef0979480a9a66a',
}

def digest(data:bytes)->str:
    return hashlib.sha256(data).hexdigest()

def once(source:str,old:str,new:str)->str:
    if source.count(old)!=1:raise ValueError('Unknown pinned memory header shape: '+old[:100])
    return source.replace(old,new)

def function(source:str,name:str)->str:
    match=re.search(r'^static GXRUNTIME_ALWAYS_INLINE [^\n]+\b'+re.escape(name)+r'\([^)]*\) \{',source,re.M)
    if not match:raise ValueError('Missing pinned CPU helper '+name)
    end=source.find('\n}',match.end())
    if end<0:raise ValueError('Missing pinned CPU helper end '+name)
    return source[match.start():end+2]

def adapt_cpu(source:str)->str:
    original_pointer=function(source,'get_ram_ptr')
    source=once(source,'#include "types.h"','#include "core/types.h"\n#include "gcnllr/memory_access.h"')
    readiness=function(source,'ppc_dispatch_poll_read_stable')
    guarded=once(readiness,'return offset <= cpu->ram_size - size;',
        'return offset <= cpu->ram_size - size && !gcn_native_memory_pending_range(offset,size);')
    source=once(source,readiness,guarded)
    helper='''/* Owner access barriers, preserving fixed MEM1 / CPUState separation. */
static GXRUNTIME_ALWAYS_INLINE bool gcnllr_memory_pointer_ready(
    CPUState* cpu,const void* pointer,u32 size,bool writing) {
#if defined(BW_GUEST_MEM1) && defined(GCNLLR_MEMORY_FIXED) && GCNLLR_MEMORY_FIXED
    if(gcn_native_memory_fixed_clear(BW_GUEST_MEM1,BW_GUEST_MEM1_SIZE,pointer,size))return true;
#endif
    return gcn_native_memory_prepare_pointer(cpu->ram,cpu->ram_size,pointer,size,writing);
}

'''
    marker='static GXRUNTIME_ALWAYS_INLINE u64 mem_read64(CPUState* cpu, u32 addr) {'
    source=once(source,marker,helper+marker)
    for bits in (8,16,32,64):
        size=bits//8
        read=function(source,f'mem_read{bits}')
        access='return *ptr;' if bits==8 else f'return read_be{bits}(ptr);'
        guarded=once(read,access,
            f'if (!gcnllr_memory_pointer_ready(cpu,ptr,{size}u,false)) return 0;\n    '+access)
        source=once(source,read,guarded)
        write=function(source,f'mem_write{bits}')
        guarded=once(write,'    clear_matching_reservation(cpu, addr);',
            f'    if (!gcnllr_memory_pointer_ready(cpu,ptr,{size}u,true)) return;\n'
            '    clear_matching_reservation(cpu, addr);')
        source=once(source,write,guarded)
    if function(source,'get_ram_ptr')!=original_pointer:raise ValueError('Pointer resolver must remain pure')
    return source

def adapt_gather(source:str)->str:
    return once(source,'     (u32)((addr) - GC_RAM_BASE) <= BW_RAM_SIZE(cpu) - (size))',
        '     (u32)((addr) - GC_RAM_BASE) <= BW_RAM_SIZE(cpu) - (size) && \\\n'
        '     !gcn_native_memory_pending_range((u32)((addr) - GC_RAM_BASE),(size)))')

def adapt_gpr(source:str)->str:
    return once(source,'            get_ram_ptr(cpu, address, 4u, NULL) != cpu->ram + offset)',
        '            gcn_native_memory_pending_range(offset,4u) ||\n'
        '            get_ram_ptr(cpu, address, 4u, NULL) != cpu->ram + offset)')

def write_if_changed(path:Path,data:bytes)->None:
    if path.is_file() and path.read_bytes()==data:return
    path.parent.mkdir(parents=True,exist_ok=True);path.write_bytes(data)

def prepare(donor_cpu_header:Path,donor_composite:Path,out:Path)->dict:
    paths={'cpu.h':donor_cpu_header,'gather_pipe.h':donor_composite/'gather_pipe.h',
           'inline_gpr.h':donor_composite/'inline_gpr.h'}
    originals={name:path.read_bytes() for name,path in paths.items()}
    for name,data in originals.items():
        if digest(data)!=PINNED_SOURCE_SHA256[name]:raise ValueError('Unknown pinned memory header identity: '+name)
    transforms={'cpu.h':adapt_cpu,'gather_pipe.h':adapt_gather,'inline_gpr.h':adapt_gpr}
    outputs={name:transforms[name](data.decode('utf-8').replace('\r\n','\n')).encode('utf-8')
             for name,data in originals.items()}
    include=out/'include'
    destinations={'cpu.h':include/'core/cpu.h','gather_pipe.h':include/'gather_pipe.h',
                  'inline_gpr.h':include/'inline_gpr.h'}
    for name,data in outputs.items():write_if_changed(destinations[name],data)
    repo=Path(__file__).resolve().parents[1]
    adapter={'header':repo/'include/gcnllr/memory_access.h','source':repo/'src/recompcore/memory_access.c'}
    receipt={'generator_sha256':digest(Path(__file__).read_bytes()),
             'sources':{name:{'path':str(paths[name].resolve()),'sha256':digest(data)} for name,data in originals.items()},
             'adapter':{name:{'path':str(path),'sha256':digest(path.read_bytes())} for name,path in adapter.items()},
             'outputs':{name:{'path':str(destinations[name].resolve()),'sha256':digest(data)} for name,data in outputs.items()},
             'include':str(include.resolve()),'cpu_header':str(destinations['cpu.h'].resolve()),
             'gather_header':str(destinations['gather_pipe.h'].resolve()),
             'inline_gpr_header':str(destinations['inline_gpr.h'].resolve()),
             'qualification':'private header overlays; compiled fixtures and real owner integration required'}
    manifest=out/'memory-ownership.json';receipt['manifest']=str(manifest.resolve())
    write_if_changed(manifest,(json.dumps(receipt,indent=2)+'\n').encode('utf-8'))
    return receipt

def main()->None:
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--cpu-header',type=Path,required=True)
    parser.add_argument('--composite',type=Path,required=True)
    parser.add_argument('--out',type=Path,required=True)
    args=parser.parse_args();print(json.dumps(prepare(args.cpu_header,args.composite,args.out)))

if __name__=='__main__':main()
