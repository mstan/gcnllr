# SPDX-License-Identifier: MIT
"""Adapt optimized donor REL bodies to the guest loader's live placement.

The opcode and register operations remain static C. Only ELF REL relocation
operands are read from actual linked instructions; there is no opcode decoder.
Generated guest code and original words stay in the private work directory.
"""
from __future__ import annotations
import argparse
from bisect import bisect_right
import json
from pathlib import Path
import re
import shutil
import tempfile
import hashlib
import os
from common import ROOT,digest,write_json
from prepare_rels import collect,array
from rel_format import executable_sections
from aurora_build import compiler_environment
from common import run
from native_module_system import resolve as resolve_system
from native_memory_ownership import prepare as prepare_memory_ownership
import native_memory_ownership
import native_dol

COMMENT=re.compile(r'// ([0-9A-F]{8}):[^\n]*\n')
LITERAL=re.compile(r'0x([0-9A-Fa-f]{8})u')
RELOCATED_HEADER='''/* Generated adapter; MIT framework glue, private guest bodies. */
#ifndef GCNLLR_RELOCATED_BODY_H
#define GCNLLR_RELOCATED_BODY_H
#include "core/cpu.h"
#include "direct_calls.h"
BwChunkFn bw_find_chunk(u32 address);
extern u32 gcn_native_rel_bias;
bool gcn_rel_call(CPUState* cpu,u32 target,u32 return_pc);
#define GCN_REL_PC(pc) ((u32)((pc) + gcn_rel_bias))
static inline u32 gcn_rel_word(CPUState* cpu,u32 address) {
#if defined(BW_GUEST_MEM1)
    /* Preserve the donor's separate fixed CPU/MEM1 objects. Loading linked
     * operands through cpu->ram makes them potential CPU-state aliases and
     * forces register/PC publication around otherwise ordinary REL operations. */
    (void)cpu;
    return read_be32(BW_GUEST_MEM1+(address & 0x1FFFFFFFu));
#else
    return read_be32(cpu->ram+(address & 0x1FFFFFFFu));
#endif
}
static inline bool gcn_rel_direct_ready(CPUState* cpu,u32 address) {
    /* Canonical REL bodies cannot be called without establishing their live
     * placement bias. A real cached DOL target can use the donor call path:
     * its original lookup plus the machine's code/interrupt approval. */
    return address<0xC0000000u && bw_find_chunk(address)!=NULL &&
           bw_direct_call_ready(cpu,address);
}
static inline bool gcn_rel_live_ready(const CPUState* cpu,u32 address) {
    /* v3's contiguous DOL interval deliberately excludes live REL code.
     * Resolve those boundaries through the host's actual live-code approval,
     * with the same exception, IRQ, depth and budget checks as donor calls. */
    return bw_direct_enabled && cpu && bw_host_can_skip &&
        bw_direct_depth<BW_DIRECT_DEPTH_MAX && !cpu->exception &&
        !(cpu->cycle_budget>0 && cpu->downcount<=-cpu->cycle_budget) &&
        bw_host_quiet(cpu) && bw_host_can_skip(bw_host_can_skip_user,cpu,address);
}
#endif
'''
REL_CALL_HELPER='''
#include <stdio.h>
static unsigned long long gcn_rel_native_calls,gcn_rel_native_chunks;
bool gcn_rel_call(CPUState* cpu,u32 target,u32 return_pc) {
    if(!gcn_rel_live_ready(cpu,target))return false;
    ++bw_direct_depth;++gcn_rel_native_calls;
    const u32 return_sp=cpu->gpr[1];unsigned zero_charge=0;
    cpu->pc=target;
    bool first=true;
    while(cpu->pc!=return_pc || cpu->gpr[1]!=return_sp) {
        if(first) {
            first=false;
            // No guest execution or host service separates the entry approval
            // from this dispatch. Only depth changed; retain its stricter
            // post-increment limit without resolving the same code twice.
            if(bw_direct_depth>=BW_DIRECT_DEPTH_MAX)break;
        } else if(!gcn_rel_live_ready(cpu,cpu->pc))break;
        const s64 before=cpu->downcount;
        if(!selected_dispatch(cpu,cpu->pc))break;
        ++gcn_rel_native_chunks;
        if(cpu->downcount>=before) {if(++zero_charge>8u)break;}
        else zero_charge=0;
    }
    --bw_direct_depth;
    // A recursive call or guest thread switch can visit the same PC with a
    // different guest frame. Only a completed return can resume this caller.
    return cpu->pc==return_pc && cpu->gpr[1]==return_sp;
}
'''


def write_if_changed(path:Path,text:str,*,newline=None):
    # Preserve existing line endings and object timestamps when logical source
    # is unchanged. Regenerating glue must not recompile every native module.
    if path.is_file() and path.read_text(encoding='utf-8')==text:return
    with path.open('w',encoding='utf-8',newline=newline) as output:output.write(text)


def verify_memory_identity(receipt:dict):
    if digest(Path(native_memory_ownership.__file__))!=receipt['generator_sha256']:
        raise ValueError('Native memory overlay producer changed')
    for group in ('sources','outputs','adapter'):
        for row in receipt[group].values():
            if digest(Path(row['path']))!=row['sha256']:
                raise ValueError('Native memory identity changed: '+row['path'])
    verify_memory_manifest(receipt)


def verify_memory_manifest(receipt:dict):
    if json.loads(Path(receipt['manifest']).read_text(encoding='utf-8'))!=receipt:
        raise ValueError('Native memory producer receipt changed')


MEMORY_HEADER_CONTRACT='0d511052013e943d1022aa79931775af7c36286e9f5959ff12b26dcacf98d328'
MEMORY_MODE_HEADER_CONTRACT='c1fa58a577d96fc98dea30703e411b182fb6db9577dd132853506031a8a629dd'


def file_identity(path:Path)->dict:
    return {'path':str(path.resolve()),'sha256':digest(path)}


def checked_identity(row:dict):
    if digest(Path(row['path']))!=row['sha256']:raise ValueError('Prepared input changed: '+row['path'])


def relative_file(root:Path,name:str)->Path:
    path=root/name
    if Path(name).is_absolute() or '..' in Path(name).parts or not path.resolve().is_relative_to(root.resolve()):
        raise ValueError('Prepared path escapes its source directory: '+name)
    return path


def code_identity(receipt:dict)->dict:
    return {k:v for k,v in receipt.items() if k not in ('memory_ownership','memory_refresh')}


def dol_identity(receipt:dict,out:Path,work:Path)->dict:
    if 'memory_refresh' in receipt:return receipt['memory_refresh']['dol_adaptation']
    if 'dol_adaptation' in receipt:return receipt['dol_adaptation']
    built=json.loads((out/'built.json').read_text(encoding='utf-8'))
    if code_identity(built['rel_adaptation'])!=code_identity(receipt):
        raise ValueError('Built receipt does not anchor this REL adaptation')
    if 'dol_adaptation' in built:return built['dol_adaptation']
    return {'path':str((work/'recompcore-system/module-system042/module-system.json').resolve()),
            'sha256':built['prior_dol_adaptation']}


def verify_dol(composite:Path,anchor:dict)->dict:
    checked_identity(anchor)
    path=Path(anchor['path']);dol=json.loads(path.read_text(encoding='utf-8'))
    if Path(dol['source']).resolve()!=(composite/'chunks_dol').resolve():raise ValueError('DOL adaptation source differs')
    if dol.get('schema')==1:
        native_dol.verify(dol,path.parent)
    elif 'schema' in dol:
        raise ValueError('Unknown DOL adaptation receipt schema')
    else:
        # Historical module-system receipts cover only their named changed
        # files. Do not upgrade the other DOL bodies to original provenance.
        for row in dol['files']:
            if digest(relative_file(composite/'chunks_dol',row['name']))!=row['after']:
                raise ValueError('Prepared DOL source changed: '+row['name'])
            if digest(relative_file(path.parent/'original',row['name']))!=row['before']:
                raise ValueError('Original DOL source backup changed: '+row['name'])
    return dol


def verify_fresh_tree(composite:Path,dol:dict,receipt:dict|None=None):
    """Keep unchanged source/metadata bound to the fresh incoming producer."""
    expected=dict(dol['incoming_composite'])
    for row in dol['files']:expected['chunks_dol/'+row['name']]=row['after']
    if receipt is not None:
        for row in receipt['files']:
            if row['path'] not in expected:raise ValueError('REL body is absent from fresh incoming provenance')
            expected[row['path']]=row['after']
        expected['gcnllr_relocated.h']=receipt['body_header']
    if native_dol.inventory(composite)!=expected:raise ValueError('Fresh composite provenance changed')


def verify_prepared(composite:Path,out:Path,work:Path,receipt:dict,*,refresh=False):
    """Verify old production identities; current unadapted DOLs are separate observations."""
    for row in receipt['files']:
        path=relative_file(composite,row['path'])
        if digest(path)!=row['after']:raise ValueError('Prepared REL source changed: '+row['path'])
        if digest(relative_file(out/'original',row['path']))!=row['before']:
            raise ValueError('Original REL source backup changed: '+row['path'])
    parents={Path(row['path']).parent for row in receipt['files']}
    for parent in parents:
        expected={row['path'] for row in receipt['files'] if Path(row['path']).parent==parent}
        actual={p.relative_to(composite).as_posix() for p in (composite/parent).glob('*.c')}
        if actual!=expected:raise ValueError('Prepared REL source set changed: '+str(parent))
    for name,expected in receipt['outputs'].items():
        if digest(relative_file(out,name))!=expected:raise ValueError('Prepared module glue changed: '+name)
    if digest(composite/'gcnllr_relocated.h')!=receipt['body_header']:raise ValueError('Prepared body contract changed')
    if digest(ROOT/'third_party/bluewake/cmake/composite/module_export.c')!=receipt['module_export_original']:
        raise ValueError('Original module export changed')
    anchor=dol_identity(receipt,out,work);dol=verify_dol(composite,anchor)
    if dol.get('schema')==1:verify_fresh_tree(composite,dol,receipt)
    if 'memory_refresh' in receipt:
        provenance=receipt['memory_refresh']
        for key in ('code_receipt','built_receipt'):checked_identity(provenance[key])
        original=json.loads(Path(provenance['code_receipt']['path']).read_text(encoding='utf-8'))
        built=json.loads(Path(provenance['built_receipt']['path']).read_text(encoding='utf-8'))
        if code_identity(original)!=code_identity(receipt) or code_identity(built['rel_adaptation'])!=code_identity(original):
            raise ValueError('Memory refresh changed original code-generation provenance')
        if built['prior_dol_adaptation']!=anchor['sha256']:raise ValueError('Original DOL anchor changed')
        if not refresh:
            checked_identity(provenance['producer']);checked_identity(provenance['overlay_producer'])
    if not refresh:verify_memory_identity(receipt['memory_ownership'])


def memory_header_contract(path:Path)->str:
    text=path.read_text(encoding='utf-8')
    marker='static inline bool gcn_native_memory_pending_range('
    if text.count(marker)!=1:raise ValueError('Unknown pending-memory header shape')
    first=text.index(marker);last=text.find('\n}',first)
    if not text.startswith(marker+'uint32_t offset,uint32_t size) {',first):
        raise ValueError('Pending-memory predicate interface changed')
    if last<0:raise ValueError('Unknown pending-memory function boundary')
    return hashlib.sha256((text[:first]+'/* refreshable pending-range implementation */'+text[last+2:]).encode()).hexdigest()


def immutable_memory_identity(receipt:dict)->dict:
    return {**receipt,'adapter':{**receipt['adapter'],'header':{'path':receipt['adapter']['header']['path']}}}


def refresh_memory(composite:Path,out:Path,work:Path)->dict:
    """Refresh only the supported common predicate, without regenerating native code."""
    path=out/'native-rels.json';receipt=json.loads(path.read_text(encoding='utf-8'))
    verify_prepared(composite,out,work,receipt,refresh=True)
    memory=receipt['memory_ownership']
    baseline_path=receipt.get('memory_refresh',{}).get('code_receipt',{}).get('path')
    original=(json.loads(Path(baseline_path).read_text(encoding='utf-8')) if baseline_path else
              json.loads((out/'built.json').read_text(encoding='utf-8'))['rel_adaptation'])
    if immutable_memory_identity(memory)!=immutable_memory_identity(original['memory_ownership']):
        raise ValueError('Memory refresh changed immutable original overlay identities')
    verify_memory_manifest(memory)
    for group in ('sources','outputs'):
        for row in memory[group].values():checked_identity(row)
    checked_identity(memory['adapter']['source'])
    header=ROOT/'include/gcnllr/memory_access.h'
    if Path(memory['adapter']['header']['path']).resolve()!=header.resolve():raise ValueError('Unexpected memory adapter header')
    policy=prepared_memory_policy(receipt,out)
    contract=policy['header_contract_sha256'] if policy else MEMORY_HEADER_CONTRACT
    if memory_header_contract(header)!=contract:raise ValueError('Memory adapter interface changed outside its pending predicate')
    producer=Path(native_memory_ownership.__file__)
    if digest(producer)!=memory['generator_sha256']:raise ValueError('Memory overlay producer changed')
    cpu=Path(memory['sources']['cpu.h']['path']);donor=ROOT/'third_party/bluewake/cmake/composite'
    # Exercise the real producer before touching the active overlay or receipts.
    with tempfile.TemporaryDirectory(prefix='memory-refresh-',dir=out) as temporary:
        staged=prepare_memory_ownership(cpu,donor,Path(temporary))
        if staged['sources']!=memory['sources'] or staged['adapter']['source']!=memory['adapter']['source']:
            raise ValueError('Memory overlay inputs changed')
        if set(staged['outputs'])!=set(memory['outputs']):raise ValueError('Memory overlay output shape changed')
        for name,row in staged['outputs'].items():
            if row['sha256']!=memory['outputs'][name]['sha256']:raise ValueError('Memory overlay body changed: '+name)
    prior=receipt.get('memory_refresh')
    if prior:
        baseline={key:prior[key] for key in ('code_receipt','built_receipt','dol_adaptation')}
    else:
        baseline={};directory=out/'memory-refresh-baseline';directory.mkdir(exist_ok=True)
        for key,source in [('code_receipt',path),('built_receipt',out/'built.json')]:
            target=directory/source.name
            if target.exists() and digest(target)!=digest(source):raise ValueError('Original refresh receipt backup changed')
            if not target.exists():shutil.copyfile(source,target)
            baseline[key]=file_identity(target)
        baseline['dol_adaptation']=dol_identity(receipt,out,work)
    updated=prepare_memory_ownership(cpu,donor,out/'memory')
    if (updated['sources']!=staged['sources'] or updated['adapter']!=staged['adapter'] or
        updated['generator_sha256']!=staged['generator_sha256'] or
        {k:v['sha256'] for k,v in updated['outputs'].items()}!={k:v['sha256'] for k,v in staged['outputs'].items()}):
        raise ValueError('Memory overlay changed between preparation passes')
    receipt['memory_ownership']=updated
    receipt['memory_refresh']={'schema':1,**baseline,'producer':file_identity(Path(__file__)),
        'overlay_producer':file_identity(producer),'header_contract_sha256':contract,
        'scope':'Common pending-memory implementation refresh; original native code producers retained'}
    verify_prepared(composite,out,work,receipt)
    write_if_changed(path,json.dumps(receipt,indent=2)+'\n',newline='\n')
    return receipt


def current_rebuild_inputs(composite:Path,out:Path,work:Path,receipt:dict)->dict:
    """Conservative current compilation/include closure, never old generation provenance."""
    roots=[out/'memory/include',ROOT/'include',ROOT/'third_party/bluewake/cmake/composite',composite,
           work/'dependencies/recompcore/GXRuntime/include',
           work/'dependencies/recompcore/Source/Core/Core/PowerPC/StaticRecomp']
    allowed=[ROOT.resolve(),composite.resolve(),out.resolve(),(work/'dependencies/recompcore').resolve()]
    paths={p.resolve() for directory in composite.glob('chunks_*') if directory.is_dir() for p in directory.glob('*.c')}
    if any(not path.is_relative_to(composite.resolve()) for path in paths):raise ValueError('Native body escapes composite directory')
    for directory in (composite,roots[2]):
        paths.update(p.resolve() for p in directory.iterdir() if p.is_file() and p.suffix in ('.h','.inc','.c'))
    if (roots[2]/'CMakeLists.txt').is_file():paths.add((roots[2]/'CMakeLists.txt').resolve())
    paths.update(relative_file(out,name).resolve() for name in receipt['outputs'])
    paths.update(Path(row['path']).resolve() for group in ('sources','outputs','adapter') for row in receipt['memory_ownership'][group].values())
    pending=list(paths)
    while pending:
        path=pending.pop()
        if len(paths)>8192:raise ValueError('Unexpected native compilation include closure')
        if path.suffix not in ('.h','.inc','.c'):continue
        for name in re.findall(r'^\s*#\s*include\s*[<"]([^>"\n]+)[>"]',path.read_text(encoding='utf-8'),re.M):
            for directory in (path.parent,*roots):
                candidate=(directory/name).resolve()
                if candidate.is_file() and any(candidate.is_relative_to(root) for root in allowed):
                    if candidate not in paths:paths.add(candidate);pending.append(candidate)
                    break
    return {'scope':'Current rebuild observations, including conservative conditional-header closure; not original code-generation provenance',
            'composite':str(composite.resolve()),'files':{str(p):digest(p) for p in sorted(paths)}}


DONOR_CMAKE_OPTIONS={
    'fixed_cpu':'BLUEWAKE_FIXED_CPU','fixed_mem1':'BLUEWAKE_FIXED_MEM1',
    'inline_fp':'BLUEWAKE_INLINE_FP','gather_pipe':'BLUEWAKE_GATHER_PIPE',
    'direct_calls':'BLUEWAKE_DIRECT_CALLS','native_j3d':'BLUEWAKE_NATIVE_J3D',
    'native_vec':'BLUEWAKE_NATIVE_VEC','native_math':'BLUEWAKE_NATIVE_MATH',
    'native_skin':'BLUEWAKE_NATIVE_SKIN','native_game_math':'BLUEWAKE_NATIVE_GAME_MATH',
    'native_entries':'BLUEWAKE_NATIVE_ENTRIES','native_gx':'BLUEWAKE_NATIVE_GX',
    'native_set4':'BLUEWAKE_NATIVE_SET4'}


def memory_policy(mode:str)->dict:
    if mode not in ('guarded','eager'):raise ValueError('Unknown module memory mode')
    return {'schema':1,'mode':mode,'expected_mode_id':1 if mode=='guarded' else 2,
        'header_contract_sha256':MEMORY_MODE_HEADER_CONTRACT,
        'definition':'GCNLLR_MEMORY_EAGER='+('0' if mode=='guarded' else '1'),
        'expected_binding':'module-owned page array' if mode=='guarded' else 'NULL; resident ownership rejected'}


def prepared_memory_policy(receipt:dict,out:Path|None=None)->dict|None:
    policy=receipt.get('module_memory')
    if policy is None:return None  # Historical receipts are guarded only.
    if not isinstance(policy,dict) or type(policy.get('schema')) is not int or type(policy.get('expected_mode_id')) is not int:
        raise ValueError('Invalid prepared module memory policy')
    if policy!=memory_policy(policy.get('mode')):raise ValueError('Prepared module memory policy changed')
    if out is not None:
        text=(out/'attach.cmake').read_text(encoding='utf-8')
        marker='# gcnllr-module-memory-v1: '+policy['mode']+' '+str(policy['expected_mode_id'])
        if text.count(marker)!=1 or text.count('GCNLLR_MEMORY_FIXED=1 '+policy['definition'])!=1:
            raise ValueError('Prepared memory policy does not match its attachment; prepare fresh provenance')
    return policy


def memory_policy_hash(policy:dict)->str:
    return hashlib.sha256(json.dumps(policy,sort_keys=True).encode()).hexdigest()


def select_memory_mode(receipt:dict,requested:str|None,out:Path)->str:
    policy=prepared_memory_policy(receipt,out)
    recorded=policy['mode'] if policy else 'guarded'
    if requested is not None and requested!=recorded:
        raise ValueError('Memory mode is immutable preparation provenance; use fresh original sources/output')
    if recorded=='eager' and policy is None:raise ValueError('Eager needs fresh explicit memory policy')
    return recorded


def cmake_cache(path:Path)->dict:
    if not path.is_file():return {}
    return {line.split(':',1)[0]:line.split('=',1)[1] for line in path.read_text(encoding='utf-8').splitlines()
            if re.match(r'^[A-Za-z0-9_]+:[^=]+=',line)}


def configure_command(cmake:str,composite:Path,out:Path,work:Path,build:Path,receipt:dict,game_id:str,env:dict)->tuple[list,dict]:
    """Fresh builds use anchored source options; historical builds retain cache policy."""
    source=(ROOT/'third_party/bluewake/cmake/composite').resolve()
    runtime=(work/'dependencies/recompcore/GXRuntime').resolve()
    abi=(work/'dependencies/recompcore/Source/Core/Core/PowerPC/StaticRecomp').resolve()
    paths={'CMAKE_HOME_DIRECTORY':source,'COMPOSITE_DIR':composite.resolve(),
           'GXRUNTIME_DIR':runtime,'ABI_DIR':abi}
    policy=prepared_memory_policy(receipt,out)
    selected=policy['mode'] if policy else 'guarded'
    cache=cmake_cache(build/'CMakeCache.txt')
    if cache:
        recorded=cache.get('GCNLLR_NATIVE_MEMORY_MODE')
        if recorded is not None and recorded!=selected:
            raise ValueError('CMake cache uses a different immutable module memory mode')
        expected=memory_policy_hash(policy) if policy else None
        fingerprint=cache.get('GCNLLR_NATIVE_MEMORY_POLICY_SHA256')
        if policy and fingerprint is not None and fingerprint!=expected:
            raise ValueError('CMake cache uses a different immutable memory policy')
        if selected=='eager' and (recorded!='eager' or fingerprint!=expected or
                cache.get('CMAKE_PROJECT_TOP_LEVEL_INCLUDES')!=str((out/'attach.cmake').resolve())):
            raise ValueError('Eager needs a fresh build directory or an existing explicit eager cache')
    if cache:
        if cache.get('CMAKE_GENERATOR','Ninja')!='Ninja':raise ValueError('CMake cache uses a different generator')
        for name,path in paths.items():
            if name not in cache or Path(cache[name]).resolve()!=path:raise ValueError('CMake cache uses different '+name)
        if cache.get('GAME_ID')!=game_id:raise ValueError('CMake cache uses a different GAME_ID')
    command=[cmake,'-S',source,'-B',build,
        '-DCMAKE_PROJECT_TOP_LEVEL_INCLUDES='+str((out/'attach.cmake').resolve())]
    anchor=dol_identity(receipt,out,work);dol=verify_dol(composite,anchor)
    current_policy=policy or {'mode':'guarded','scope':'Historical implicit guarded; no mode-export assertion'}
    if selected=='eager' and dol.get('schema')!=1:
        raise ValueError('Eager requires fresh schema1 DOL preparation provenance')
    if policy:command+=['-DGCNLLR_NATIVE_MEMORY_MODE='+selected,
        '-DGCNLLR_NATIVE_MEMORY_POLICY_SHA256='+memory_policy_hash(policy)]
    if dol.get('schema')!=1:
        # Keep the historical cached rebuild route. It has no anchored donor
        # preparation options, so never manufacture fresh options from it.
        if not cache:
            raise ValueError('Historical DOL provenance requires an existing verified CMake cache; prepare fresh sources for a cold build')
        return command,{'mode':'historical cached configuration','module_memory':current_policy,'dol_adaptation':anchor,
                        'scope':'Only named historical DOL files have original adaptation provenance'}
    producer=dol['input_producer'];checked_identity(producer)
    prepared=json.loads(Path(producer['path']).read_text(encoding='utf-8'))
    for name in DONOR_CMAKE_OPTIONS:
        if type(prepared.get(name)) is not bool:raise ValueError('Prepared donor option is missing or not boolean: '+name)
    if not prepared['fixed_cpu'] or not prepared['fixed_mem1']:
        raise ValueError('The integrated native module requires prepared fixed CPU and MEM1')
    if prepared['native_entries'] or prepared['native_gx']:
        raise ValueError('This cold path does not produce the additional native entry/GX replay catalog')
    command += ['-G','Ninja','-DGAME_ID='+game_id,'-DCOMPOSITE_DIR='+str(composite.resolve()),
        '-DGXRUNTIME_DIR='+str(runtime),'-DABI_DIR='+str(abi)]
    command += ['-D'+option+'='+('ON' if prepared[name] else 'OFF') for name,option in DONOR_CMAKE_OPTIONS.items()]
    if not cache:
        cc=shutil.which(env.get('CC','cc'),path=env['PATH']);cxx=shutil.which(env.get('CXX','c++'),path=env['PATH'])
        if not cc or not cxx:raise ValueError('Native configuration requires the shared C/C++ toolchain')
        command += ['-DCMAKE_C_COMPILER='+cc,'-DCMAKE_CXX_COMPILER='+cxx,'-DCMAKE_BUILD_TYPE=Release',
            '-DCMAKE_C_FLAGS=-march=x86-64',
            '-DCMAKE_SHARED_LINKER_FLAGS=','-DCOMPOSITE_OPTIMIZATION_LEVEL=2',
            '-DCOMPOSITE_COLD_SOURCES_FILE=','-DCOMPOSITE_EXTRA_SOURCES=']
    return command,{'mode':'anchored prepared donor source','module_memory':current_policy,'dol_adaptation':anchor,'prepared_blocks':producer,
        'options':{name:prepared[name] for name in DONOR_CMAKE_OPTIONS},
        'scope':'Configure inputs for this rebuild; original DOL/REL producer receipts remain unchanged'}


def fixed_mem1_ranges(tables:str)->list[tuple[int,int]]:
    """Exact compiled intervals, not a guessed DOL address envelope."""
    found=re.search(r'static const StaticRecompRange s_chunk_ranges\[\] = \{(.*?)\};',tables,re.S)
    if not found:raise ValueError('Missing native chunk ranges')
    rows=re.findall(r'\{0x([0-9A-Fa-f]+)u,\s*0x([0-9A-Fa-f]+)u\},',found[1])
    remainder=re.sub(r'\{0x[0-9A-Fa-f]+u,\s*0x[0-9A-Fa-f]+u\},','',found[1])
    if not rows or remainder.strip():raise ValueError('Unsupported native chunk range table')
    result=[];previous_end=0
    for first,last in rows:
        first,last=int(first,16),int(last,16)
        if first&3 or last&3 or first<previous_end or last<=first or last>0x100000000:
            raise ValueError('Invalid native chunk ranges')
        previous_end=last
        if last<=0x80000000 or first>=0x81800000:continue
        if first<0x80000000 or last>0x81800000:
            raise ValueError('Native chunk crosses cached MEM1 boundary')
        if result and result[-1][1]==first:result[-1]=(result[-1][0],last)
        else:result.append((first,last))
    if not result:raise ValueError('Missing fixed MEM1 native code')
    return result


def adapt_module_export(export:str,tables:str)->str:
    ranges=fixed_mem1_ranges(tables)
    predicate=' ||\n           '.join(f'(address>=0x{first:08X}u && address<0x{last:08X}u)'
                                        for first,last in ranges)
    original='static int selected_dispatch(CPUState* ctx, u32 address)\n{'
    if export.count(original)!=1:raise ValueError('Unexpected donor selected dispatcher')
    return export.replace(original,'''
#include "gcnllr/native_rel.h"
u32 gcn_native_rel_bias;
static bool gcn_rel_operands_enabled;
static GcnNativeRelResolver gcn_rel_resolver;
static void* gcn_rel_resolver_user;
static bool gcn_rel_resolve_here(CPUState*,u32,u32*,u32*);
static inline bool gcnllr_has_fixed_mem1_code(u32 address) {
    return '''+predicate+''';
}
static int selected_dispatch(CPUState* ctx, u32 address)
{
    // A live REL resolver only admits aligned cached MEM1 addresses. Fixed
    // chunks and enabled mod extras retain the donor dispatcher, including
    // its replacement/host-call order. Exact chunk intervals preserve gaps.
    // Other live MEM1 addresses need no failed search of the static table.
    if (gcn_rel_resolver && address>=0x80000000u && address<0x81800000u &&
        !(address&3u) && !gcnllr_has_fixed_mem1_code(address) &&
        !bluewake_mod_extra_find(address)) {
        u32 canonical,bias;
        if (gcn_rel_resolve_here(ctx,address,&canonical,&bias)) {
            if(!gcn_rel_operands_enabled)return 0;
            DolRecompFunction fn=dolrecomp_find_original(canonical);
            if (!fn) return 0;
            const u32 previous_bias=gcn_native_rel_bias;
            gcn_native_rel_bias=bias;
            fn(ctx);
            gcn_native_rel_bias=previous_bias;
            return 1;
        }
    }''')+'''
#if defined(BW_GUEST_MEM1)
#include "gcnllr/native_rel_module.inc"
#else
/* Portable checked provider for modules without fixed native MEM1 storage. */
static bool gcn_rel_resolve_here(CPUState* cpu,u32 address,u32* canonical,u32* bias) {
    return gcn_rel_resolver && gcn_rel_resolver(gcn_rel_resolver_user,cpu,address,canonical,bias);
}
#endif
'''


def block_end(text,start):
    cursor=start
    while cursor<len(text) and text[cursor].isspace():cursor+=1
    if text[cursor]!='{':raise ValueError('Expected generated instruction block')
    depth=0
    for end in range(cursor,len(text)):
        if text[end]=='{':depth+=1
        elif text[end]=='}':
            depth-=1
            if not depth:return end+1
    raise ValueError('Unterminated generated instruction block')


def adapt(text,start,code,relocations,*,operand_offsets=None):
    counts={offset:0 for offset in relocations}
    edits=[]
    functions=list(re.finditer(r'^[ \t]*(?:(?:static|inline)[ \t]+)*void[ \t]+\w+\(CPUState\*[ \t]+ctx_param\)[ \t]*\{',text,re.MULTILINE))
    function_starts=[m.start() for m in functions]
    labels=[]
    for i,m in enumerate(functions):
        end=functions[i+1].start() if i+1<len(functions) else len(text)
        labels.append(set(re.findall(r'^\s*label_([0-9A-F]{8}):',text[m.end():end],re.MULTILINE)))
    operand_indices={offset:i for i,offset in enumerate(operand_offsets or ())}
    if operand_offsets is not None and not set(relocations)<=operand_indices.keys():
        raise ValueError('Missing prepared relocation operand')
    operand_name=f'gcn_rel_operands_{start:08X}'
    def word_operand(offset,site):
        return (f'{operand_name}[{operand_indices[offset]}]' if operand_offsets is not None else
                f'gcn_rel_word(ctx, GCN_REL_PC({site}))')
    for match in COMMENT.finditer(text):
        address=int(match[1],16);offset=address-start
        if offset not in relocations:continue
        kind=relocations[offset];counts[offset]+=1
        site=f'0x{address:08X}u'
        word=int.from_bytes(code[offset:offset+4],'big')
        if kind==10:
            end=block_end(text,match.end())
            # R_PPC_REL24 changes the relative displacement, not AA/LK. AOT
            # knows those bits and the branch operation from the original.
            if word&2:raise ValueError('REL24 instruction has AA set')
            link=f'ctx->lr = GCN_REL_PC(0x{address+4:08X}u);' if word&1 else ''
            function=bisect_right(function_starts,match.start())-1
            resume=word&1 and function>=0 and f'{address+4:08X}' in labels[function]
            return_pc=f'GCN_REL_PC(0x{address+4:08X}u)' if word&1 else 'ctx->lr'
            continuation=(f'\n        if (called && ctx->pc=={return_pc} && gcn_rel_live_ready(ctx,{return_pc}))\n'
                          f'            goto label_{address+4:08X};') if resume else ''
            replacement=('    {\n        '+link+'\n'
                f'        const u32 linked = {word_operand(offset,site)};\n'
                f'        ctx->pc = GCN_REL_PC({site}) + (u32)((s32)(linked << 6) >> 6 & ~3);\n'
                f'        const bool called = gcn_rel_call(ctx,ctx->pc,{return_pc});\n'
                f'        (void)called;{continuation}\n'
                '        return;\n    }')
            edits.append((match.end(),end,replacement))
        elif kind in (4,6):
            cursor=match.end()
            following=COMMENT.search(text,cursor)
            end=following.start() if following else len(text)
            body=text[cursor:end]
            # All supported REL16_LO/HA instructions carry one signed D-form
            # immediate. Keep the statically emitted register/opcode behavior.
            immediate=re.compile(r'\(u32\)\(s32\)\(-?\d+\)')
            operand=f'(u32)(s32)(s16){word_operand(offset,site)}'
            operands=list(immediate.finditer(body))
            if len(operands)!=1:raise ValueError(f'Unsupported generated relocation operand {address:08X}: {body[:400]}')
            selected=operands[0]
            edits.append((cursor+selected.start(),cursor+selected.end(),operand))
        else:raise ValueError(f'Unsupported relocation kind {kind}')
    if any(n==0 for n in counts.values()):raise ValueError('A relocated instruction has no static body')
    parts=[];cursor=0
    for a,b,replacement in edits:
        if a<cursor:raise ValueError('Overlapping native relocation edits')
        parts.extend((text[cursor:a],replacement));cursor=b
    parts.append(text[cursor:]);text=''.join(parts)
    # Local entry tables and switch cases use canonical compile-time labels.
    # CPU PC, LR, memory-observation CIA and precise-resume addresses stay real.
    lines=[]
    for line in text.splitlines(keepends=True):
        if 'const u32 pc = ctx->pc;' in line:line=line.replace('ctx->pc;','ctx->pc - gcn_rel_bias;')
        if 'switch (ctx->pc)' in line:line=line.replace('switch (ctx->pc)','switch (ctx->pc - gcn_rel_bias)')
        if not (line.lstrip().startswith(('//','case ')) or 'pc >=' in line or 'pc <=' in line or '(pc - ' in line):
            # Already wrapped operands are left alone; each other code address
            # literal denotes an actual instruction/CIA or return continuation.
            def relocate(m):
                if not start<=int(m[1],16)<=start+len(code):return m[0]
                if line[max(0,m.start()-11):m.start()]=='GCN_REL_PC(':return m[0]
                return 'GCN_REL_PC('+m[0]+')'
            line=LITERAL.sub(relocate,line)
        lines.append(line)
    text=''.join(lines)
    # Cross-chunk donor calls need an actual-address resolver. Keep local
    # optimized blocks/returns now; don't call a canonical function on a
    # different live REL bias. DOL direct-call optimization is untouched.
    text=text.replace('bw_direct_call_ready(', 'gcn_rel_direct_ready(')
    # Donor loop extraction emits separate static loop_ functions, which
    # execute with the same module placement as their caller. Every generated
    # CPU-only body needs a local snapshot of that placement, not just func_.
    text=re.sub(r'(^[ \t]*(?:(?:static|inline)[ \t]+)*void[ \t]+\w+\(CPUState\*[ \t]+ctx_param\)[ \t]*\{)',
        r'\1\n    const u32 gcn_rel_bias = gcn_native_rel_bias;',text,flags=re.MULTILINE)
    declaration=f'extern u32 {operand_name}[];\n' if operand_offsets is not None else ''
    return '#include "gcnllr_relocated.h"\n'+declaration+text,counts


def module_attachment(out:Path,policy:dict)->str:
    return f'''# gcnllr-module-memory-v1: {policy['mode']} {policy['expected_mode_id']}
function(gcnllr_attach_relocated)
  if(NOT DEFINED GCNLLR_NATIVE_MEMORY_MODE OR NOT "${{GCNLLR_NATIVE_MEMORY_MODE}}" STREQUAL "{policy['mode']}" OR
     NOT DEFINED GCNLLR_NATIVE_MEMORY_POLICY_SHA256 OR NOT "${{GCNLLR_NATIVE_MEMORY_POLICY_SHA256}}" STREQUAL "{memory_policy_hash(policy)}")
    message(FATAL_ERROR "Module memory mode differs from its immutable preparation")
  endif()
  set(_target "g${{GAME_ID}}_recomp")
  get_target_property(_sources ${{_target}} SOURCES)
  list(REMOVE_ITEM _sources module_export.c)
  set_property(TARGET ${{_target}} PROPERTY SOURCES "${{_sources}}")
  target_sources(${{_target}} PRIVATE "{(out/'module_export.c').as_posix()}")
  target_sources(${{_target}} PRIVATE "{(ROOT/'src/recompcore/memory_access.c').as_posix()}")
  target_include_directories(${{_target}} BEFORE PRIVATE "{(out/'memory/include').as_posix()}" "{(ROOT/'include').as_posix()}")
  target_compile_definitions(${{_target}} PRIVATE GCNLLR_MEMORY_FIXED=1 {policy['definition']})
  set_source_files_properties("{(out/'module_export.c').as_posix()}" PROPERTIES INCLUDE_DIRECTORIES "{out.as_posix()};{(ROOT/'include').as_posix()};{(ROOT/'third_party/bluewake/cmake/composite').as_posix()}")
endfunction()
cmake_language(DEFER CALL gcnllr_attach_relocated)
'''


def prepare_edge_filter(out: Path, watch_file: Path) -> tuple[Path, dict]:
    """Build-select direct edges using the title's actual host observations."""
    addresses = json.loads(watch_file.read_text(encoding='utf-8'))
    if (not isinstance(addresses, list) or not addresses or len(addresses) >= 4096 or
        any(type(address) is not int or address & 3 or not 0x80003100 <= address < 0x81800000
            for address in addresses) or addresses != sorted(set(addresses))):
        raise ValueError('Edge watch needs a sorted, unique list of aligned cached MEM1 addresses')
    stage = out/'edge-filter'
    stage.mkdir(exist_ok=True)
    watch, exports, attach = (stage/name for name in ('watch.inc','exports.c','attach.cmake'))
    watch_c = ''.join(f'    0x{address:08X}u,\n' for address in addresses)
    write_if_changed(watch, 'static const u32 bw_edge_watch_list[] = {\n'+watch_c+'};\n', newline='\n')
    write_if_changed(exports, '''#include <stdbool.h>
#ifdef _WIN32
__declspec(dllexport)
#else
__attribute__((visibility("default")))
#endif
int gcnllr_module_edge_filter_v1(bool enabled) {
    extern int bluewake_composite_edge_filter(bool);
    return bluewake_composite_edge_filter(enabled);
}
''', newline='\n')
    write_if_changed(attach, f'''function(gcnllr_attach_title_edges)
  if(NOT BLUEWAKE_DIRECT_CALLS)
    message(FATAL_ERROR "Title edge watch requires prepared direct calls")
  endif()
  target_sources(g${{GAME_ID}}_recomp PRIVATE "{exports.as_posix()}")
  set_property(SOURCE direct_calls.c APPEND PROPERTY
    COMPILE_DEFINITIONS [=[BW_EDGE_WATCH_INCLUDE="{watch.as_posix()}"]=])
endfunction()
cmake_language(DEFER CALL gcnllr_attach_title_edges)
''', newline='\n')
    return attach, {'addresses': addresses, 'sources': [file_identity(path) for path in (watch, exports, attach)]}


def prepare(composite:Path,files:Path,out:Path,modules:set[int],cpu_header:Path,*,dol_adaptation:Path|None=None,memory_mode:str="guarded"):
    out.mkdir(parents=True,exist_ok=True)
    policy=memory_policy(memory_mode)
    prior=out/'native-rels.json'
    retained=json.loads(prior.read_text(encoding='utf-8')) if prior.is_file() else None
    if retained:
        select_memory_mode(retained,memory_mode,out)
        if dol_adaptation is None or file_identity(dol_adaptation)!=dol_identity(retained,out,out.parent.parent):
            raise ValueError('Retained REL DOL anchor changed')
        verify_memory_identity(retained['memory_ownership'])
        for name,expected in retained['outputs'].items():
            checked_identity({'path':str(relative_file(out,name)),'sha256':expected})
        if digest(ROOT/'third_party/bluewake/cmake/composite/module_export.c')!=retained['module_export_original']:
            raise ValueError('Retained module export changed')
    if memory_header_contract(ROOT/'include/gcnllr/memory_access.h')!=policy['header_contract_sha256']:
        raise ValueError('Fresh mode preparation requires its reviewed semantic memory header')
    if memory_mode=='eager':
        if dol_adaptation is None or verify_dol(composite,file_identity(dol_adaptation)).get('schema')!=1:
            raise ValueError('Eager requires fresh schema1 DOL preparation provenance')
    memory=(retained['memory_ownership'] if retained else
            prepare_memory_ownership(cpu_header,ROOT/'third_party/bluewake/cmake/composite',out/'memory'))
    metadata=(composite/'rel_modules.inc').read_text()
    originals=collect(files, work=out)
    prior_path=out/'native-rels.json'
    prior=json.loads(prior_path.read_text()) if prior_path.is_file() else {}
    prior_files={row['path']:row for row in prior.get('files',[])}
    rows=[];sections=[];inputs={};pending=[];operand_rows=[]
    for name,data in originals.items():
        module_id,codes=executable_sections(data)
        if modules and module_id not in modules:continue
        if len(codes)!=1:raise ValueError('Audit multiple executable sections before adapting this donor module')
        inputs[name]=__import__('hashlib').sha256(data).hexdigest()
        directories=list(composite.glob('chunks_*_'+str(module_id)))
        if len(directories)!=1:raise ValueError(f'Expected one donor REL directory for {module_id}')
        for section in codes:
            covered=set()
            found=re.search(r'\{'+str(module_id)+r'u, '+str(section.index)+r'u, 0x([0-9A-F]+)u, 0x([0-9A-F]+)u\}',metadata)
            if not found or int(found[2],16)!=len(section.code):raise ValueError('Donor/original section mismatch')
            canonical=int(found[1],16);key=f'rel_{module_id}_{section.index}'
            operand_offsets=tuple(sorted(section.relocations))
            operand_rows.append((module_id,section.index,canonical,len(section.code),operand_offsets))
            words=[int.from_bytes(section.code[i:i+4],'big') for i in range(0,len(section.code),4)]
            masks=[0xFFFFFFFF]*len(words)
            for offset,kind in section.relocations.items():masks[offset//4]=0xFC000003 if kind==10 else 0xFFFF0000
            sections.append((module_id,section.index,canonical,len(section.code),key,words,masks))
            for path in sorted(directories[0].glob('*.c')):
                relative=str(path.relative_to(composite)).replace('\\','/')
                previous=prior_files.get(relative)
                original=out/'original'/path.parent.name/path.name
                if previous:
                    if digest(path) not in (previous['before'],previous['after']) or not original.is_file() or digest(original)!=previous['before']:
                        raise ValueError('Previously adapted REL changed: '+relative)
                elif '#include "gcnllr_relocated.h"' in path.read_text():
                    raise ValueError('Adapted source has no original identity: '+relative)
                if original.exists():text=original.read_text()
                else:
                    original.parent.mkdir(parents=True,exist_ok=True);shutil.copyfile(path,original);text=original.read_text()
                text,system_operations=resolve_system(text)
                emitted={int(m[1],16) for m in COMMENT.finditer(text)}
                local_relocations={o:k for o,k in section.relocations.items() if canonical+o in emitted}
                adapted,counts=adapt(text,canonical,section.code,local_relocations,operand_offsets=operand_offsets)
                covered.update(counts)
                pending.append((path,adapted))
                rows.append({'path':relative,'before':digest(original),
                    'after':__import__('hashlib').sha256(adapted.encode()).hexdigest(),
                    'relocated_sites':len(counts),'system_operations':system_operations})
                if previous and rows[-1]!=previous:
                    raise ValueError('Retained REL adaptation changed: '+relative)
            if covered!=set(section.relocations):raise ValueError('Missing generated relocation sites: '+name)
    if not sections:raise ValueError('No matching original REL modules')
    if retained:
        if (inputs!=retained['original_inputs'] or len(sections)!=retained['sections'] or
            {r['path'] for r in rows}!={r['path'] for r in retained['files']} or
            hashlib.sha256(RELOCATED_HEADER.replace('\n',os.linesep).encode()).hexdigest()!=retained['body_header']):
            raise ValueError('Retained REL preparation identity changed')
        header=composite/'gcnllr_relocated.h'
        if header.exists() and digest(header)!=retained['body_header']:
            raise ValueError('Retained REL header changed')
        for path,adapted in pending:
            previous=prior_files[path.relative_to(composite).as_posix()]
            if digest(path) not in (previous['before'],previous['after']):
                raise ValueError('Regenerated REL changed during resume')
            write_if_changed(path,adapted,newline='\n')
        write_if_changed(header,RELOCATED_HEADER)
        verify_prepared(composite,out,out.parent.parent,retained)
        return retained
    # Validate every body first. A rejected source shape must not leave a
    # half-adapted code tree with an old or incomplete execution catalog.
    for path,adapted in pending:write_if_changed(path,adapted,newline='\n')
    write_if_changed(composite/'gcnllr_relocated.h',RELOCATED_HEADER)
    catalog=['#include "gcnllr/native_rel.h"\n']
    for mid,sec,base,size,offsets in operand_rows:
        catalog.append(f'u32 gcn_rel_operands_{base:08X}[{max(1,len(offsets))}];\n')
        catalog.append(array(f'gcn_rel_offsets_{base:08X}',offsets or (0,)))
    catalog.append('static u64 gcn_rel_operand_bindings,gcn_rel_operand_words;\n')
    catalog.append('RECOMP_MODULE_EXPORT int gcnllr_bind_rel_operands_v1(u32 id,u32 section,const u8* code,u32 size) {\n')
    catalog.append('    if(!code)return 0;\n    u32* output;const u32* offsets;u32 count,expected;\n    switch(id) {\n')
    for mid,sec,base,size,offsets in operand_rows:
        catalog.append(f'    case {mid}u: if(section!={sec}u)return 0;output=gcn_rel_operands_{base:08X};'
                       f'offsets=gcn_rel_offsets_{base:08X};count={len(offsets)}u;expected={size}u;break;\n')
    catalog.append('    default:return 0;\n    }\n    if(size!=expected)return 0;\n'
                   '    for(u32 i=0;i<count;i++)output[i]=read_be32(code+offsets[i]);\n'
                   '    ++gcn_rel_operand_bindings;gcn_rel_operand_words+=count;gcn_rel_operands_enabled=true;return 1;\n}\n')
    for mid,sec,base,size,key,words,masks in sections:
        catalog += [array(key+'_words',words),array(key+'_masks',masks)]
    catalog.append('static const GcnNativeRelSection gcn_rel_sections[] = {\n')
    for mid,sec,base,size,key,_,_ in sections:
        catalog.append(f'    {{{mid}u,{sec}u,0x{base:08X}u,{size}u,{key}_words,{key}_masks}},\n')
    catalog+=['};\n',f'static const GcnNativeRelCatalog gcn_rel_catalog = {{GCN_NATIVE_REL_ABI,{len(sections)}u,gcn_rel_sections}};\n']
    write_if_changed(out/'rel_catalog.inc',''.join(catalog))
    original_export=ROOT/'third_party/bluewake/cmake/composite/module_export.c'
    export=adapt_module_export(original_export.read_text(),(composite/'module_tables.inc').read_text())
    export+='''
#include "rel_catalog.inc"
RECOMP_MODULE_EXPORT const GcnNativeRelCatalog* gcnllr_get_rel_catalog(void) {return &gcn_rel_catalog;}
RECOMP_MODULE_EXPORT void gcnllr_set_rel_resolver(GcnNativeRelResolver fn,void* user) {
    if(!fn)fprintf(stderr,"[native-rel-calls] calls=%llu chunks=%llu\\n",gcn_rel_native_calls,gcn_rel_native_chunks);
    if(!fn)fprintf(stderr,"[native-rel-operands] bindings=%llu words=%llu\\n",(unsigned long long)gcn_rel_operand_bindings,(unsigned long long)gcn_rel_operand_words);
    gcn_rel_resolver=fn;gcn_rel_resolver_user=user;gcn_native_rel_bias=0;gcn_rel_operands_enabled=false;
}
'''
    export=export.replace('#include "rel_catalog.inc"','#include "gcnllr_relocated.h"\n'+REL_CALL_HELPER+'\n#include "rel_catalog.inc"')
    write_if_changed(out/'module_export.c',export)
    # Override only this generated build, preserving both donor checkouts.
    cmake=module_attachment(out,policy)
    write_if_changed(out/'attach.cmake',cmake)
    receipt={'generator':digest(Path(__file__)),'original_inputs':inputs,'sections':len(sections),'files':rows,
        'module_export_original':digest(original_export),'outputs':{n:digest(out/n) for n in ('rel_catalog.inc','module_export.c','attach.cmake')},
        'body_header':digest(composite/'gcnllr_relocated.h'),'memory_ownership':memory,'module_memory':policy,
        'native_execution_headers':{name:digest(ROOT/'include/gcnllr'/name) for name in
            ('native_rel.h','native_rel_view.h','native_rel_module.inc','memory_watch.h')},
        'operand_strategy':'separate native tables prepared after live section verification',
        'operand_words':sum(len(row[4]) for row in operand_rows),'qualification':'generated only; contract and real-loader execution required',
        'temporary_limit':'Relocated direct branches run through a guarded native call loop and local continuations; live code verification and bounded chassis fallback retained'}
    if dol_adaptation is not None:receipt['dol_adaptation']=file_identity(dol_adaptation)
    write_json(out/'native-rels.json',receipt);return receipt


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--composite',type=Path,required=True);p.add_argument('--files',type=Path)
    p.add_argument('--out',type=Path,required=True);p.add_argument('--module',type=int,action='append',default=[])
    p.add_argument('--build-directory',type=Path);p.add_argument('--work-root',type=Path,required=True);p.add_argument('--jobs',type=int,default=2)
    p.add_argument('--game-id',required=True)
    p.add_argument('--memory-mode',choices=('guarded','eager'),
        help='Fresh module policy (default guarded); rebuilds infer recorded mode and cannot reselect it')
    p.add_argument('--dol-adaptation',type=Path,help='Exact DOL adaptation receipt; required for new preparation')
    p.add_argument('--edge-watch',type=Path,
        help='Build-select the indirect-edge filter using a JSON list of title host-observed addresses')
    mode=p.add_mutually_exclusive_group()
    mode.add_argument('--build-only',action='store_true',help='Strictly verify and build an existing private source adaptation')
    mode.add_argument('--refresh-memory',action='store_true',help='Refresh only a compatible common memory predicate; preserve prepared native code identities')
    args=p.parse_args()
    if args.jobs<1:p.error('--jobs must be positive')
    if args.refresh_memory and args.memory_mode is not None:
        p.error('--refresh-memory cannot select or change module memory mode')
    if not re.fullmatch('[A-Z0-9]{6}',args.game_id):p.error('Expected a six-character game ID')
    args.composite=args.composite.resolve();args.out=args.out.resolve();args.work_root=args.work_root.resolve()
    if args.dol_adaptation:args.dol_adaptation=args.dol_adaptation.resolve()
    if args.dol_adaptation and (args.build_only or args.refresh_memory):
        existing=json.loads((args.out/'native-rels.json').read_text(encoding='utf-8'))
        if file_identity(args.dol_adaptation)!=dol_identity(existing,args.out,args.work_root):
            raise ValueError('Explicit DOL adaptation differs from the prepared code anchor')
    if args.refresh_memory:
        r=refresh_memory(args.composite.resolve(),args.out.resolve(),args.work_root.resolve())
    elif args.build_only:
        r=json.loads((args.out/'native-rels.json').read_text())
        select_memory_mode(r,args.memory_mode,args.out)
        verify_prepared(args.composite,args.out,args.work_root,r)
    else:
        if args.files is None:p.error('Preparing new native code needs --files')
        if args.dol_adaptation is None:p.error('Preparing new native code needs --dol-adaptation')
        existing=args.out/'native-rels.json'
        selected=args.memory_mode or 'guarded'
        if existing.is_file():
            prior=json.loads(existing.read_text(encoding='utf-8'))
            selected=select_memory_mode(prior,args.memory_mode,args.out)
            if prepared_memory_policy(prior,args.out) is None:
                raise ValueError('Old attachments require fresh preparation, not generation-provenance relabelling')
        dol=verify_dol(args.composite,file_identity(args.dol_adaptation))
        if selected=='eager' and dol.get('schema')!=1:
            raise ValueError('Eager requires fresh schema1 DOL preparation provenance')
        if dol.get('schema')==1 and not (args.out/'native-rels.json').is_file():
            verify_fresh_tree(args.composite,dol)
        r=prepare(args.composite.resolve(),args.files.resolve(),args.out.resolve(),set(args.module),
                  args.work_root/'dependencies/recompcore/GXRuntime/include/core/cpu.h',
                  dol_adaptation=args.dol_adaptation,memory_mode=selected)
    if args.dol_adaptation and file_identity(args.dol_adaptation)!=dol_identity(r,args.out,args.work_root):
        raise ValueError('Explicit DOL adaptation differs from the prepared code anchor')
    print(json.dumps({'sections':r['sections'],'files':len(r['files']),'relocated_sites':sum(v['relocated_sites'] for v in r['files'])}))
    if args.build_directory:
        env=compiler_environment(args.work_root);cmake=shutil.which('cmake',path=env['PATH'])
        if not cmake:raise ValueError('CMake is required')
        verify_prepared(args.composite,args.out,args.work_root,r)
        observed=current_rebuild_inputs(args.composite,args.out,args.work_root,r)
        write_json(args.out/'current-rebuild-inputs.json',observed)
        configure,configuration=configure_command(cmake,args.composite,args.out,args.work_root,args.build_directory,r,args.game_id,env)
        if args.edge_watch:
            attachment, edge_filter = prepare_edge_filter(args.out, args.edge_watch.resolve())
            configuration['edge_filter'] = edge_filter
            configure.append('-DCMAKE_PROJECT_bluewake_composite_INCLUDE='+str(attachment))
        elif cmake_cache(args.build_directory/'CMakeCache.txt').get('CMAKE_PROJECT_bluewake_composite_INCLUDE'):
            raise ValueError('Supply the title edge watch for this build directory')
        configuration['argv']=list(map(str,configure))
        run(configure,env=env,log=args.out/'configure.log')
        run([cmake,'--build',args.build_directory,'--target','g'+args.game_id+'_recomp','--parallel',args.jobs],env=env,log=args.out/'build.log')
        verify_prepared(args.composite,args.out,args.work_root,r)
        if current_rebuild_inputs(args.composite,args.out,args.work_root,r)!=observed:
            raise ValueError('Native compilation inputs changed while building')
        if args.edge_watch:
            for source in configuration['edge_filter']['sources']:
                checked_identity(source)
        module=args.build_directory/('g'+args.game_id+'_recomp.dll')
        write_json(args.out/'built.json',{'module':str(module.resolve()),'sha256':digest(module),'rel_adaptation':r,
            'dol_adaptation':dol_identity(r,args.out,args.work_root),
            'prior_dol_adaptation':dol_identity(r,args.out,args.work_root)['sha256'],
            'configuration':configuration,'module_memory':configuration['module_memory'],
            'current_rebuild_inputs':{'path':str((args.out/'current-rebuild-inputs.json').resolve()),
                'sha256':digest(args.out/'current-rebuild-inputs.json'),'verified_after_build':True,
                'scope':observed['scope']},
            'cmake_cache':digest(args.build_directory/'CMakeCache.txt'),'qualification':'built native live REL candidate; actual execution required'})
if __name__=='__main__':main()
