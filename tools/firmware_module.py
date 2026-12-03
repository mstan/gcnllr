# SPDX-License-Identifier: GPL-3.0-or-later
"""Prepare fixed-storage firmware using pinned BlueWake's native CPU passes.

One module owns the existing CPU/MEM1. The firmware ABI only adds native
functions; it never initializes guest bytes or creates another machine state.
"""
import importlib.util
import re
from pathlib import Path
from common import ROOT,digest,write_json
from title_providers import root as provider_root,inputs as provider_inputs,source as provider_source


def imported(name):
    path=ROOT/f'third_party/bluewake/scripts/windows/{name}.py'
    spec=importlib.util.spec_from_file_location('gcn_firmware_'+name,path)
    module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
    return module


def caller_source():
    """The module TU must undo the hook macro forced into guest chunk TUs."""
    return '''
#undef gcn_firmware_services_call
bool gcn_firmware_services_call(CPUState*,u32);
bool gcn_ipl_module_caller(CPUState* cpu,u32 address) {
    /* Caller observes all preceding FIFO bytes, just as a native MMIO edge. */
#if GCNLLR_LOCAL_FIRMWARE_SERVICES
    if(cpu!=&bw_guest_cpu)return false;
    bw_gather_pipe_drain();return gcn_firmware_services_call(&bw_guest_cpu,address);
#else
    if(!caller)return false;
    bw_gather_pipe_drain();return caller(cpu,address);
#endif
}
'''


def prepare(generated:Path,out:Path,names:list[str],runtime:Path,*,complete=False,prepared=False,lean=False,memory=False,behaviour=False,native_gx_inline=False,local_services=False,native_calls=False):
    if local_services and not native_gx_inline:raise ValueError('Local services require their complete native GX caller group')
    # The pinned behaviour pass explicitly follows lean_memory/lean_deadlines.
    # Their combination is a build-selected donor pipeline, not a new timing
    # model: RAM observation guards and out-of-line deadline refunds remain.
    lean=lean or memory or behaviour
    if prepared and lean:raise ValueError('Select one native block implementation')
    if out.exists():raise ValueError('Use a new immutable firmware module preparation')
    chunks=out/'chunks';chunks.mkdir(parents=True)
    global_cpu=imported('global_guest_cpu');headers=imported('chunk_headers')
    rename=lambda text:re.sub(r'\bfunc_([0-9A-Fa-f]{8})\b',r'gcn_ipl_func_\1',text)
    outputs={};ranges=[];inputs={};block_counts={};hooked=[];execution_counts={}
    caller_entries=()
    hook=lambda text,entries:(text,[])
    if provider_root(False):
        from firmware_services import hook,ENTRIES
        caller_entries=ENTRIES
        inputs.update({str(path):digest(path) for path in provider_inputs()})
    direct=None
    if native_calls:
        from firmware_direct_calls import DirectCalls,HEADER
        direct=DirectCalls(generated,names)
        inputs.update(direct.inputs)
        (out/'module-direct-calls.h').write_text(HEADER)
        outputs[str(out/'module-direct-calls.h')]=digest(out/'module-direct-calls.h')
    if native_gx_inline:
        from firmware_native_gx import ENTRIES as GX_ENTRIES
        caller_entries=tuple(sorted(set(caller_entries+GX_ENTRIES)))
        inputs[str(provider_source('hooks/firmware_native_gx.py'))]=digest(provider_source('hooks/firmware_native_gx.py'))
    # Memory-touching semantic fallbacks must use CPUState.ram_size, rather
    # than the title module's larger backing allocation. Keep one CPU state,
    # aliases and journals; namespace only these native operation functions.
    helper_sources=[runtime/'src/core'/name for name in
                    ('cpu_interpreter_float.c','cpu_interpreter_integer.c')]
    symbols=set()
    for path in helper_sources:
        text=path.read_text()
        symbols.update(re.findall(r'^(?!static\b)(?:[A-Za-z_]\w*[ \t]+)+([A-Za-z_]\w*)\([^;]*?\)\s*\{',text,re.M))
        inputs[str(path)]=digest(path)
    if len(symbols)<30:raise ValueError('Unknown pinned native semantic helper layout')
    aliases='/* Native operations only: no instruction decoder. */\n'+''.join(
        f'#define {name} gcn_ipl_semantic_{name}\n' for name in sorted(symbols))
    (out/'semantic-aliases.h').write_text(aliases)
    for path in helper_sources:
        (out/('semantic-'+path.name)).write_text('#include "semantic-aliases.h"\n#include "'+path.as_posix()+'"\n')
    inline=ROOT/'third_party/bluewake/cmake/composite/inline_fp.h'
    text=re.sub(r'^(#define (ppc_\w+)\b)',lambda m:'#undef '+m[2]+'\n'+m[1],inline.read_text(),flags=re.M)
    (out/'inline_fp.h').write_text(text);inputs[str(inline)]=digest(inline)
    for path in generated.glob('*.h'):
        target=out/path.name;target.write_text(rename(path.read_text()),newline='\n')
        outputs[str(target)]=digest(target);inputs[str(path)]=digest(path)
    for name in names:
        path=generated/'chunks'/name;inputs[str(path)]=digest(path)
        text=path.read_text()
        if prepared or lean:
            from firmware_blocks import transform
            text,count=transform(text,lean=lean,memory=memory);block_counts[name]=count
        text,entries=hook(text,caller_entries)
        hooked.extend(entries)
        if direct:
            text,direct_count=direct.transform(text,name)
            execution_counts[name]={'native_calls':direct_count}
        if behaviour:
            # Guarded native services must remain at uncharged entries. Running
            # this after hooking also keeps those entry heads precise. Borrow
            # only generic passes; no title address/watch list enters firmware.
            text,returns=imported('return_ranges').transform(text)
            text,heads=imported('behaviour_timing').transform(text,loop_checks=True)
            execution_counts.setdefault(name,{}).update(return_ranges=returns,batched_heads=heads)
        text=global_cpu.transform(text,path)
        text=headers.transform(text,path,inline_fp=True,gather_pipe=True)
        text=rename(text)
        target=chunks/name;target.write_text(text,newline='\n');outputs[str(target)]=digest(target)
        match=re.search(r'void gcn_ipl_func_([0-9A-Fa-f]{8})\(CPUState\* ctx_param\)',text)
        if not match:raise ValueError('Missing chunk entry: '+name)
        address=int(match[1],16)
        table=re.search(r'pc_table_'+match[1]+r'\[(\d+)\]',text)
        if not table:raise ValueError('Missing bounded native entry table: '+name)
        size=int(table[1])*4
        # The retained capture spans the later apploader arena. Never execute
        # its stale pre-load bytes when the real disc installs the apploader.
        if not 0x81200000<=address<0x81300000:
            ranges.append((address,size))
            if complete and 0x80000000<=address and address+size<=0x81800000:
                ranges.append((address-0x80000000,size))
    if complete and sorted(hooked)!=sorted(caller_entries):raise ValueError('Native CPU block preparation lost BIOS caller entries')
    ranges.sort()
    bridge='''/* Native caller bridge; bound once by the actual machine owner. */
#include "semantic-aliases.h"
#include "gcnllr/firmware_module.h"
bool gcn_ipl_module_caller(CPUState*,u32);
#define gcn_firmware_services_call gcn_ipl_module_caller
'''
    (out/'module-caller.h').write_text(bridge)
    source='''#include "gcnllr/firmware_module.h"
#include "gather_pipe_batch.h"
#include "dispatch_loop.h"
extern CPUState bw_guest_cpu;
extern u8 bw_guest_mem1[];
static GcnFirmwareModuleCaller caller;
static GcnFirmwareModuleBoundary owner_boundary;
static void* owner;
static u64 retired,handoffs;
'''+caller_source()+'''
static void bind_context(GcnFirmwareModuleCaller value,GcnFirmwareModuleBoundary boundary,void* user){
    caller=value;owner_boundary=boundary;owner=user;retired=0;handoffs=0;
}
static u64 calls(void){return retired;}
static u64 turns(void){return handoffs;}
'''
    for address,size in ranges:source+=f'void gcn_ipl_func_{address:08X}(CPUState*);\n'
    source+='static const GcnFirmwareModuleRange ranges[]={\n'
    source+=''.join(f'    {{0x{address:08X}u,0x{size:X}u}},\n' for address,size in ranges)+'};\n'
    source+='''static bool covered(u32 address) {
    u32 lo=0,hi=sizeof(ranges)/sizeof(*ranges);
    while(lo<hi){u32 mid=lo+(hi-lo)/2;
        if(address<ranges[mid].first)hi=mid;
        else if((u64)address>=(u64)ranges[mid].first+ranges[mid].size)lo=mid+1;
        else return true;
    }return false;
}
static bool boundary(void* unused,CPUState* cpu,u32 address) {
    (void)unused;
    return !covered(address) || (owner_boundary && owner_boundary(owner,cpu,address));
}
static int execute(CPUState* cpu,u32 address) {
    if(!covered(address))return 0;
'''
    if behaviour:
        # The complete immutable coverage consists of only a few contiguous
        # regions. Avoid two binary searches over hundreds of chunk ranges at
        # every native edge; retain exactly the same excluded arena and bounds.
        merged=[]
        for first,size in ranges:
            if merged and merged[-1][0]+merged[-1][1]==first:
                merged[-1]=(merged[-1][0],merged[-1][1]+size)
            else:merged.append((first,size))
        begin=source.index('static bool covered(u32 address) {')
        end=source.index('\nstatic bool boundary(',begin)
        source=source[:begin]+'static bool covered(u32 address) {\n    return '+ ' ||\n        '.join(
            f'(u32)(address-0x{first:08X}u)<0x{size:X}u' for first,size in merged)+';\n}\n'+source[end:]
    if direct:
        from firmware_direct_calls import RUNTIME
        marker='static int execute(CPUState* cpu,u32 address) {'
        source=source.replace(marker,RUNTIME+'\n'+marker)
    if complete:source+='    const int done=dolrecomp_call(cpu,address);if(done)++retired;return done;\n'
    else:
        for address,size in ranges:
            source+=f'    if((u32)(address-0x{address:08X}u)<0x{size:X}u){{gcn_ipl_func_{address:08X}(cpu);++retired;return 1;}}\n'
        source+='    return 0;\n'
    source+='''}
static bool dispatch(CPUState* cpu) {
    if(cpu!=&bw_guest_cpu || cpu->ram!=bw_guest_mem1 || cpu->ram_size!=0x1800000u)return false;
    ++handoffs;
    return bluewake_chassis_dispatch_loop(cpu,cpu->pc,execute,boundary,NULL)!=0;
}
#ifdef _WIN32
__declspec(dllexport)
#else
__attribute__((visibility("default")))
#endif
const GcnFirmwareModuleApi* gcnllr_firmware_module_v2(void) {
    static const GcnFirmwareModuleApi api={GCN_FIRMWARE_MODULE_ABI,sizeof(GcnFirmwareModuleApi),
        GXRUNTIME_CPU_ABI_VERSION,sizeof(CPUState),GCN_FIRMWARE_IPL_SHA256,0x1800000u,
        sizeof(ranges)/sizeof(*ranges),ranges,dispatch,bind_context,calls,turns};
    return &api;
}
'''
    if local_services:
        source+='''
static bool local_services_call(CPUState* cpu,u32 address) {
    if(cpu!=&bw_guest_cpu || cpu->ram!=bw_guest_mem1 || cpu->ram_size!=0x1800000u)return false;
    return gcn_firmware_services_call(&bw_guest_cpu,address);
}
#ifdef _WIN32
__declspec(dllexport)
#else
__attribute__((visibility("default")))
#endif
const GcnFirmwareServicesApi* gcnllr_firmware_services_v1(void) {
    static const GcnFirmwareServicesApi api={GCN_FIRMWARE_SERVICES_ABI,sizeof(GcnFirmwareServicesApi),
        gcn_firmware_services_bind,local_services_call,
        gcn_firmware_services_calls,gcn_firmware_services_failed};
    return &api;
}
'''
    source='#undef gcn_firmware_services_call\n#include "firmware_identity.h"\n#include "gcnllr/firmware_services.h"\n'+('#include "generated.h"\n' if complete else '')+source
    (out/'module-export.c').write_text(source)
    for name in ('module-caller.h','module-export.c','semantic-aliases.h','semantic-cpu_interpreter_float.c',
                 'semantic-cpu_interpreter_integer.c','inline_fp.h'):outputs[str(out/name)]=digest(out/name)
    if prepared or lean:
        if not sum(block_counts.values()):raise ValueError('No eligible prepared native blocks')
        for path in (ROOT/'tools/firmware_blocks.py',ROOT/'third_party/bluewake/scripts/windows/fast_blocks.py',
                     ROOT/'third_party/bluewake/scripts/windows/chunk_pool.py'):
            inputs[str(path)]=digest(path)
        if memory:
            for name in ('lean_memory','lean_deadlines'):
                path=ROOT/f'third_party/bluewake/scripts/windows/{name}.py'
                inputs[str(path)]=digest(path)
        if behaviour:
            for name in ('return_ranges','behaviour_timing'):
                path=ROOT/f'third_party/bluewake/scripts/windows/{name}.py'
                inputs[str(path)]=digest(path)
    record={'generator':digest(Path(__file__)),'inputs':inputs,'outputs':outputs,'local_services':local_services,'native_calls':native_calls,
            'ranges':ranges,'complete':complete,'native_gx_inline':native_gx_inline,'caller_entries':list(caller_entries),'passes':['fixed CPU storage','fixed physical24-MiB memory','inline FP','gather bytes','guarded caller entries','native boundary loop'],
            'prepared_blocks':block_counts,'execution_preparation':execution_counts,
            'block_policy':'behaviour-memory-return-ranges' if behaviour and memory else 'behaviour-return-ranges' if behaviour else 'lean-memory-deadlines' if memory else 'lean-observation-pc' if lean else 'prepared-all-pc' if prepared else 'reference',
            'donor_passes':{name:digest(ROOT/f'third_party/bluewake/scripts/windows/{name}.py') for name in ('global_guest_cpu','chunk_headers')},
            'initialization':'none; uses the existing module CPU and MEM1','qualification':'unbuilt derived native functions'}
    write_json(out/'firmware-module.json',record);return record
