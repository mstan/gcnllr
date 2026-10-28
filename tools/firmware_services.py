# SPDX-License-Identifier: MIT
"""Adapt the maintained BIOS SDK providers to the current native CPU ABI.

Original MIT providers stay in src/cpu; generated adapter sources are private
build inputs. No firmware bytes are emitted by this tool. Host integration is
deliberately separate from source preparation and requires real-route checks.
"""
from __future__ import annotations
import re
import copy
import hashlib
import json
from pathlib import Path
from common import ROOT,digest,write_json


def once(text,old,new):
    if text.count(old)!=1:raise ValueError('Unknown BIOS service source form: '+old[:100])
    return text.replace(old,new)


COMPAT=r'''/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_IPL_COMPAT_H
#define GCNLLR_IPL_COMPAT_H
#include "gcnllr/recompcore_cpu.h"
#include "gcnllr/firmware_services.h"
#include "gcnllr/memory_access.h"
#include <string.h>
#ifndef GCNLLR_FIRMWARE_SPANS
#define GCNLLR_FIRMWARE_SPANS 0
#endif
#ifndef GCNLLR_FIRMWARE_PLANNED_LAYOUT
#define GCNLLR_FIRMWARE_PLANNED_LAYOUT 0
#endif
extern u64 gcn_ipl_spent;
bool gcn_ipl_writing(CPUState*,u32,u32);
int gcn_fifo_try_submit(CPUState*,const u8*,u32);
int gcn_ipl_matrix_service(CPUState*,int);
int gcn_ipl_transform_service(CPUState*);
int gcn_ipl_gx_su(CPUState*);
int gcn_ipl_math(CPUState*);
int gcn_ipl_gx(CPUState*);
int gcn_ipl_gx_tev_order(CPUState*);
int gcn_ipl_gx_tex_load(CPUState*);
bool gcn_ipl_texture_sampler(CPUState*);
int gcn_ipl_font(CPUState*);
int gcn_ipl_font_glyph(CPUState*);
int gcn_ipl_font_quad(CPUState*);
static inline bool gcn_mem_in_mem1(u32 a,u32 n) {
    u32 p=a&0x1fffffffu;
    return (a&0x3e000000u)==0 && p<=GCN_NATIVE_MEMORY_BYTES && n<=GCN_NATIVE_MEMORY_BYTES-p;
}
static inline u8* gcn_ipl_span(CPUState* c,u32 a,u32 n) {
    if(!c->ram || !gcn_mem_in_mem1(a,n))return NULL;
    const u32 p=a&0x1fffffffu;
    if(p>c->ram_size || n>c->ram_size-p)return NULL;
    u8* v;
#if GCNLLR_FIRMWARE_SPANS
    v=!g_ppc_guest_aliases_overlap_mem1 && (a&0x80000000u)?c->ram+p:get_ram_ptr(c,a,n,NULL);
#else
    v=get_ram_ptr(c,a,n,NULL);
#endif
    if(v!=c->ram+p || !gcn_native_memory_prepare_pointer(c->ram,c->ram_size,v,n,false))return NULL;
    return v;
}
static inline u8* gcn_ipl_resolve(CPUState* c,u32 a,u32 n,u32* available) {
    u8* p=gcn_ipl_span(c,a,n);
    if(available)*available=p?c->ram_size-(a&0x1fffffffu):0;
    return p;
}
static inline u64 gcn_aot_fnv1a64(const u8* p,u32 n) {
    u64 h=0xcbf29ce484222325ull;
    for(u32 i=0;i<n;i++){h^=p[i];h*=0x100000001b3ull;}return h;
}
static inline int gcn_reservation_hit(u32 a,u32 b) {
    return ((a^b)&0x1fffffe0u)==0;
}
static inline void gcn_ipl_publish(CPUState* c,u32 a,u8* p,const u8* data,u32 n) {
    if(!gcn_ipl_writing(c,a,n))return;
    if(g_mem_write_journal && n)g_mem_write_journal(a&0x1fffffffu,n,g_mem_write_journal_user);
    /* A native bulk output may start on a halfword, crossing a reservation
     * granule between its first and last byte. Test the whole written range. */
    if(c->reserve_valid && n) {
        const u32 first=a&0x1fffffffu,reserved=c->reserve_addr&0x1fffffe0u;
        if((u64)reserved+32u>first && (u64)first+n>reserved)c->reserve_valid=false;
    }
    memcpy(p,data,n);
}
static inline void gcn_ipl_bus_write(CPUState* c,u32 a,u64 v,u8 n) {
    if(gcn_ipl_flush_writes(c) && c->external_write)c->external_write(c,a,v,n);
}
static inline void gcn_ipl_write32(CPUState* c,u32 a,u32 v) {
#if GCNLLR_FIRMWARE_SPANS
    if((a&0x80000000u) && !(a&3u) && !g_ppc_guest_aliases_overlap_mem1 && gcn_mem_in_mem1(a,4) &&
       c->ram && (a&0x1fffffffu)<=c->ram_size && 4<=c->ram_size-(a&0x1fffffffu)) {
        const u8 bytes[4]={(u8)(v>>24),(u8)(v>>16),(u8)(v>>8),(u8)v};
        gcn_ipl_publish(c,a,c->ram+(a&0x1fffffffu),bytes,4);return;
    }
#endif
    if(get_ram_ptr(c,a,4,NULL)) {if(!gcn_ipl_writing(c,a,4))return;}
    else if(!gcn_ipl_flush_writes(c))return;
    mem_write32(c,a,v);
}
static inline void gcn_ipl_write16(CPUState* c,u32 a,u16 v) {
#if GCNLLR_FIRMWARE_SPANS
    if((a&0x80000000u) && !(a&1u) && !g_ppc_guest_aliases_overlap_mem1 && gcn_mem_in_mem1(a,2) &&
       c->ram && (a&0x1fffffffu)<=c->ram_size && 2<=c->ram_size-(a&0x1fffffffu)) {
        const u8 bytes[2]={(u8)(v>>8),(u8)v};
        gcn_ipl_publish(c,a,c->ram+(a&0x1fffffffu),bytes,2);return;
    }
#endif
    if(get_ram_ptr(c,a,2,NULL)) {if(!gcn_ipl_writing(c,a,2))return;}
    else if(!gcn_ipl_flush_writes(c))return;
    mem_write16(c,a,v);
}
static inline void gcn_ipl_write8(CPUState* c,u32 a,u8 v) {
#if GCNLLR_FIRMWARE_SPANS
    if((a&0x80000000u) && !g_ppc_guest_aliases_overlap_mem1 && gcn_mem_in_mem1(a,1) &&
       c->ram && (a&0x1fffffffu)<c->ram_size) {
        gcn_ipl_publish(c,a,c->ram+(a&0x1fffffffu),&v,1);return;
    }
#endif
    if(get_ram_ptr(c,a,1,NULL)) {if(!gcn_ipl_writing(c,a,1))return;}
    else if(!gcn_ipl_flush_writes(c))return;
    mem_write8(c,a,v);
}
#define mem_write32 gcn_ipl_write32
#define mem_write16 gcn_ipl_write16
#define mem_write8 gcn_ipl_write8
static inline void mem_write32_cia(CPUState* c,u32 a,u32 v,u32 pc) {c->pc=pc;mem_write32(c,a,v);}
static inline void mem_write16_cia(CPUState* c,u32 a,u16 v,u32 pc) {c->pc=pc;mem_write16(c,a,v);}
static inline void mem_write8_cia(CPUState* c,u32 a,u8 v,u32 pc) {c->pc=pc;mem_write8(c,a,v);}
#endif
'''


def adapt(name,text):
    # All original headers name the old ABI. Replace only the include surface;
    # original provider algorithms, identity guards and EABI decisions remain.
    text=re.sub(r'^#include "[^"\n]+"\n','',text,flags=re.M)
    text='#include "compat.h"\n'+text
    text=text.replace('c->external_write(c,','gcn_ipl_bus_write(c,')
    text=re.sub(r'\b(?:cpu|c)->halted\b','false',text)
    text=re.sub(r'\b(?:cpu|c)->cycles\b','gcn_ipl_spent',text)
    if name=='ipl_math':
        text=once(text,'return cpu->ram+offset;','return gcn_ipl_span(cpu,address,48);')
        text=once(text,'return c->ram+offset;','return gcn_ipl_span(c,a,n);')
        text=once(text,'gcn_native_code_invalidate(a,n);memcpy(destination,bytes,n);',
                  'gcn_ipl_publish(c,a,destination,bytes,n);')
        first=text.index('gcn_native_code_invalidate(address,48);memcpy(destination,bytes,48);')
        text=text[:first]+text[first:].replace('gcn_native_code_invalidate(address,48);memcpy(destination,bytes,48);',
                  'gcn_ipl_publish(cpu,address,destination,bytes,48);',1)
        text=once(text,'gcn_native_code_invalidate(address,48);memcpy(destination,bytes,48);',
                  'gcn_ipl_publish(c,address,destination,bytes,48);')
        text=once(text,'gcn_mem_resolve(c,parameters_address,&available)','gcn_ipl_resolve(c,parameters_address,12,&available)')
        text=once(text,'gcn_mem_resolve(c,(u32)a,&available)','gcn_ipl_resolve(c,(u32)a,4,&available)')
        text=once(text,'gcn_mem_resolve(c,(u32)b,&available)','gcn_ipl_resolve(c,(u32)b,4,&available)')
        # The same spelling occurs in the transform binding and matrix binding;
        # both need at most348 bytes, safely bounded in real MEM1.
        text=text.replace('gcn_mem_resolve(cpu,cpu->pc,&available)','gcn_ipl_resolve(cpu,cpu->pc,348,&available)')
        text=once(text,'gcn_mem_resolve(cpu,0x81307DE8u,&available)','gcn_ipl_resolve(cpu,0x81307DE8u,56,&available)')
        text=once(text,'gcn_mem_resolve(cpu,0x8145D448u,&available)','gcn_ipl_resolve(cpu,0x8145D448u,8,&available)')
    else:
        # Both span helpers carry the actual requested size. Never materialize
        # the remainder of MEM1 just to obtain a pointer to a small object.
        if name=='ipl_gx':
            text=once(text,'gcn_mem_resolve(c,a,&available)','gcn_ipl_resolve(c,a,n,&available)')
            # The old bridge demanded2048 cycles for both entry points, even
            # when GXBegin is clean(25) or SU is disabled(34). Derive a pure
            # planner from the maintained provider's own validation/cost model.
            # The plan only reads; code bindings and all actual effects remain
            # in the admitted implementation. Do not mutate CPU.sp to plan SU.
            begin=text.index('int gcn_ipl_gx_su(CPUState* c) {')
            end=text.index('    gcn_ipl_spent+=cycles;',begin)
            planner=text[begin:end].replace('int gcn_ipl_gx_su(CPUState* c)',
                'u32 gcn_ipl_gx_su_cost(CPUState* c,u32 service_sp)',1)
            planner=once(planner,'const u32 sp=c->gpr[1];','const u32 sp=service_sp;')
            planner=once(planner,'if(!skip) su_coordinate(c,base,data,map,coord);','(void)map;(void)coord;')
            planner=once(planner,'if(map!=255 && !skip) su_coordinate(c,base,data,map,coord);','(void)coord;')
            planner+='    return cycles;\n}\n'
            begin=text.index('static int begin(CPUState* c) {')
            end=text.index('    if(dirty) {',begin)
            planner+=text[begin:end].replace('static int begin(','u32 gcn_ipl_gx_begin_cost(',1)
            planner+='''    if(!dirty)return 25u;
    const u32 su=gcn_ipl_gx_su_cost(c,sp-40u);
    return su?47u+su:0;
}
'''
            text+='\n'+planner
        else:
            text=once(text,'gcn_mem_resolve(c,address,&available)','gcn_ipl_resolve(c,address,size,&available)')
            text=once(text,'gcn_mem_resolve(c,text_address,&available)','gcn_ipl_resolve(c,text_address,1024,&available)')
            # A read-only planner obtains the variable layout cost before the
            # bridge accepts the operation. No output or architectural store.
            begin=text.index('static int layout(CPUState* c) {')
            first=text.index('    for(u32 n=0;n<written;n++) mem_write16_cia',begin)
            planner=text[begin:first].replace('static int layout(','u32 gcn_ipl_font_layout_cost(',1)
            planner+='    return 256u+192u*measured+128u*breaks+24u*newlines;\n}\n'
            text+='\n'+planner
            from firmware_font_plan import compose
            text=compose(text,once)
    if 'gcn_mem_resolve(' in text or 'gcn_native_code_invalidate(' in text:
        raise ValueError('Unadapted memory effect in '+name)
    return text


def prepare(out:Path):
    out.mkdir(parents=True,exist_ok=True)
    outputs={'compat.h':COMPAT}
    sources={}
    for name in ('ipl_math','ipl_gx','ipl_font'):
        source=ROOT/'src/cpu'/(name+'.c')
        sources[str(source)]=digest(source)
        outputs[name+'.c']=adapt(name,source.read_text())
    sources[str(ROOT/'tools/firmware_font_plan.py')]=digest(ROOT/'tools/firmware_font_plan.py')
    for name,text in outputs.items():(out/name).write_text(text,newline='\n')
    record={'generator':digest(Path(__file__)),'sources':sources,
            'outputs':{name:digest(out/name) for name in outputs},
            'qualification':'Prepared only; current ABI compile, contract and real BIOS route required'}
    write_json(out/'services.json',record)
    return record


ENTRIES=(0x81339F14,0x81339F48,0x813074CC,0x81307628,0x8130786C,
         0x81307938,0x8132D870,0x81307B14,0x8134D934,0x8134C924,
         0x8134CCF8,0x8134B1B8,0x81309474,0x813095A8,0x813096F4,
         0x8130B3E4,0x81308B6C)
HOOK='/* gcnllr: BIOS native caller services at uncharged block entries */'


def hook(source,caller_entries=ENTRIES):
    """Only hook complete block entries; an interior instruction stays native.

    Apply after optional prepaid preparation. The hook precedes the charge,
    so a successful service cannot charge a translated block twice.
    """
    if HOOK in source:return source,[]
    entries=[]
    for pc in caller_entries:
        marker=f'label_{pc:08X}:\n    ctx->pc = 0x{pc:08X}u;\n'
        begin=source.find(marker)
        if begin<0:continue
        end=begin+len(marker)
        if not source[end:].startswith('    cycle_block_prepaid = dolrecomp_block_can_precharge('):continue
        insertion=f'    if (gcn_firmware_services_call(ctx,0x{pc:08X}u)) return;\n'
        source=source[:end]+insertion+source[end:];entries.append(pc)
    if entries:
        source=once(source,'#include "../generated.h"\n',
            '#include "../generated.h"\n#include "gcnllr/firmware_services.h"\n'+HOOK+'\n')
    return source,entries


def prepare_firmware(work,generated,parent):
    """Compose checked SDK entries without recompiling unchanged chunks.

    The source index borrows immutable, hash-checked parent chunks. Its header
    directory stays the parent's, preserving existing compiler cache keys.
    Derived source and provider identities remain a separate receipt.
    """
    generated=generated.resolve();base=generated.parents[1]
    if parent.get('caller_services'):raise ValueError('Firmware caller services are already prepared')
    policy={'mode':'bios-sdk-callers-v1','generator':digest(Path(__file__)),
            'planner_generator':digest(ROOT/'tools/firmware_font_plan.py'),
            'bridge':digest(ROOT/'src/firmware_services/bridge.c'),
            'interface':digest(ROOT/'include/gcnllr/firmware_services.h'),
            'providers':{name:digest(ROOT/f'src/cpu/{name}.c') for name in ('ipl_math','ipl_gx','ipl_font')},
            'parent_receipt_sha256':digest(base/'firmware-native.json')}
    identity=copy.deepcopy(parent['identity']);identity['caller_services']=policy
    key=hashlib.sha256(json.dumps(identity,sort_keys=True).encode()).hexdigest()[:16]
    destination=work/'recompcore-system'/('sdk-firmware-'+key)
    stamp=destination/'firmware-native.json'
    if stamp.exists():
        from recompcore_build import firmware_identity
        found=firmware_identity(destination/'native/generated')
        if found['identity']!=identity:raise ValueError('SDK firmware identity differs')
        return destination/'native/generated'
    if destination.exists():raise ValueError('Incomplete SDK source preparation; audit it before retrying')
    destination.mkdir(parents=True)
    outputs={};sources=[];entries=[]
    for name,sha in parent['outputs'].items():
        source=(base/name).resolve();source.relative_to(base)
        if digest(source)!=sha:raise ValueError('Parent firmware source changed')
        if source.suffix=='.c' and source.parent.name=='chunks':
            text,pcs=hook(source.read_text());entries.extend(pcs)
            if pcs:
                target=destination/name;target.parent.mkdir(parents=True,exist_ok=True)
                target.write_text(text,newline='\n');outputs[name]=digest(target)
            else:target=source
            sources.append({'path':str(target),'sha256':digest(target),'name':name})
        elif source.parent==generated:
            target=destination/name;target.parent.mkdir(parents=True,exist_ok=True)
            target.write_bytes(source.read_bytes());outputs[name]=digest(target)
    if sorted(entries)!=sorted(ENTRIES):raise ValueError('Firmware lacks the complete checked BIOS caller group')
    manifest=destination/'native/generated/chunk-sources.json'
    write_json(manifest,{'sources':sources})
    outputs['native/generated/chunk-sources.json']=digest(manifest)
    if digest(base/'firmware-native.json')!=policy['parent_receipt_sha256']:
        raise ValueError('Parent receipt changed during SDK preparation')
    record=copy.deepcopy(parent)
    record.update(identity=identity,outputs=outputs,caller_services={
        'policy':policy,'parent_generated':str(generated),'header_directory':str(generated),
        'source_manifest':'native/generated/chunk-sources.json','entries':[f'{pc:08X}' for pc in sorted(entries)]},
        native_execution='unverified native SDK caller group')
    write_json(stamp,record)
    return destination/'native/generated'


if __name__=='__main__':
    import argparse
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out',type=Path,required=True)
    print(prepare(parser.parse_args().out))
