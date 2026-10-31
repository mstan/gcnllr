# SPDX-License-Identifier: GPL-3.0-or-later
"""Build native SDK transactions from attested title metadata and original C.

The backend lowers original instructions, not decompiled game logic. Title
addresses, callee ranges and source fingerprints belong to the supplied plan.
The original CPU bodies remain the build-time floor and per-input decline path.
Uses the pinned BlueWake native_gx_gen.py/native_gx_run.h/native_gx.c lowering;
see THIRD_PARTY.md. This does not relicense original framework glue or guest data.
"""
from __future__ import annotations
import bisect
import importlib.util
import json
from pathlib import Path
import re
from common import ROOT, digest, write_json

BACKEND = ROOT/'third_party/bluewake/scripts/windows/native_gx_gen.py'
RUNTIME = ROOT/'third_party/bluewake/cmake/composite/native_gx_run.h'
KERNEL = ROOT/'third_party/bluewake/cmake/composite/native_gx.c'

def _load_backend():
    spec=importlib.util.spec_from_file_location('gcnllr_graphics_lowering',BACKEND)
    module=importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module

gen=_load_backend()

def _write(path,text):
    path.parent.mkdir(parents=True,exist_ok=True)
    path.write_text(text,encoding='utf-8',newline='\n')

def _identity(path):
    return {'path':str(path.resolve()),'sha256':digest(path)}

def _address(value):
    if type(value) is not int or not 0<=value<=0xfffffffc or value&3:
        raise ValueError('Expected an aligned 32-bit instruction address')
    return value

def read_plan(path,expected_dol_sha256):
    plan=json.loads(path.read_text(encoding='utf-8'))
    if plan.get('schema')!=1 or plan.get('chunk_bytes')!=0x4000:
        raise ValueError('Unsupported SDK transaction plan/prepared-C layout')
    if not re.fullmatch('[0-9a-f]{64}',expected_dol_sha256 or '') or plan.get('dol_sha256')!=expected_dol_sha256:
        raise ValueError('SDK plan differs from the verified original DOL')
    for key,source in (('lowerer_sha256',BACKEND),('runtime_sha256',RUNTIME),('kernel_sha256',KERNEL)):
        if plan.get(key)!=digest(source):raise ValueError('SDK backend identity changed: '+key)
    chunks=plan.get('source_chunks')
    if not isinstance(chunks,dict) or not chunks:raise ValueError('Missing SDK source fingerprints')
    for name,sha in chunks.items():
        if Path(name).name!=name or not re.fullmatch(r'chunk_\w+_[0-9A-F]{8}\.c',name) or not re.fullmatch('[0-9a-f]{64}',sha):
            raise ValueError('Invalid original SDK chunk identity')
    functions=plan.get('functions')
    if not isinstance(functions,list) or not functions:raise ValueError('Empty SDK function plan')
    entries=set()
    for row in functions:
        entry=_address(row['entry'])
        if entry in entries or not re.fullmatch(r'[A-Za-z_]\w*',row.get('name',''),re.ASCII):
            raise ValueError('Duplicate entry or unsafe SDK operation name')
        entries.add(entry)
        ranges=row.get('ranges')
        if not ranges or not all(isinstance(r,list) and len(r)==2 and _address(r[0])<_address(r[1]) for r in ranges):
            raise ValueError('Invalid SDK instruction ranges')
        if not any(first<=entry<end for first,end in ranges):raise ValueError('SDK entry outside its ranges')
        for site,targets in row.get('indirect',{}).items():
            _address(int(site,0))
            if not targets:raise ValueError('Empty indirect target set')
            for target in targets:_address(target)
    return plan

def normalize_view(text):
    """Restore parser metadata only; never alter compiled reference bodies."""
    leader=re.compile(r'(\nlabel_([0-9A-F]{8}):\n(?:    if \(ctx->downcount[^\n]*\n'
        r'        ctx->pc = 0x[0-9A-F]{8}u;\n        return;\n    }\n)?)'
        r'    cycle_block_prepaid = true;\n    ctx->downcount -= (\d+)u;\n    goto (bwfast_\d+);\n')
    def restore(m):
        return (m[1]+f'    ctx->pc = 0x{m[2]}u;\n'
            +f'    cycle_block_prepaid = dolrecomp_block_can_precharge(ctx, {m[3]}u);\n'
            +f'    ctx->downcount -= cycle_block_prepaid ? {m[3]}u : 1u;\n'
            +f'    if (cycle_block_prepaid) goto {m[4]};\n')
    text=leader.sub(restore,text)
    text=text.replace('    bool bw_ool = false;\n','')
    text=text.replace('    if (__builtin_expect(bw_ool, 0) &&\n        ctx->cycle_deadline_budget > 0 &&',
                      '    if (ctx->cycle_deadline_budget > 0 &&')
    text=re.sub(r'bw_(read|write)(8|16|32|64)_ato\(&bw_ool, ctx, ',r'bw_\1\2_at(ctx, ',text)
    text=re.sub(r'bw_direct_call_ready\(ctx, (?:0x[0-9A-F]{8}u|target)\)',
                'bw_direct_call_ready(ctx)',text)
    return re.sub(r'bw_direct_call_ready\(ctx\) &&\n +bw_inline_gpr_memory_ready\(ctx, \d+u\)',
                  'bw_direct_call_ready(ctx)',text)

class ReplayGen(gen.Gen):
    def call(self,native,chunk,target,ret,boundary):
        # A compiler ABI tail can be a precise external entry rather than a
        # basic-block leader. Recognize its ACTUAL original C/ISA shape; do
        # not invent a block or hard-code a title address. Only fresh external
        # entries have the precise one-cycle-per-instruction floor below.
        if boundary and not self.in_ranges(native,target):
            helper=self.precise_gpr_tail(target)
            if helper is not None:
                first,kind=helper
                native.returns.add(ret)
                if self.in_ranges(native,ret):native.reach.add(ret)
                native.boundaries.add(target)
                count=33-first
                lines=[f'            if (!gx_silent(&s,0x{target:08X}u) || !gx_block(&s,{count}u)) return 0;',
                       f'            lr = 0x{ret:08X}u;', '            s.suffix = 0u;']
                for register in range(first,32):
                    offset=(register-32)*4
                    if kind=='stw':
                        lines.append(f'            gx_stp32(&s,0x{target+(register-first)*4:08X}u,g11+(u32)(s32)({offset}),g{register});')
                    else:
                        lines.append(f'            g{register} = gx_ld32(&s,g11+(u32)(s32)({offset}));')
                lines += [f'            if (!gx_silent(&s,0x{ret:08X}u)) return 0;',f'            goto label_{ret:08X};']
                return '\n'.join(lines)+'\n'
        return super().call(native,chunk,target,ret,boundary)
    def precise_gpr_tail(self,target):
        try:chunk=self.chunk(target)
        except (SystemExit,LookupError):return None
        def instruction(address):
            label=f'\nlabel_{address:08X}:\n'
            if chunk.main.count(label)!=1:return None
            fragment=chunk.main.split(label,1)[1].split('\nlabel_',1)[0]
            guard=f'if (!cycle_block_prepaid && !dolrecomp_charge_precise(ctx, 1u, 0x{address:08X}u)) return;'
            if guard not in fragment:return None
            return fragment
        body=instruction(target)
        if body is None:return None
        operation=re.search(rf'// {target:08X}: (stw|lwz) +r(\d+), (-\d+)\(r11\)',body)
        if operation is None:return None
        kind,first,offset=operation[1],int(operation[2]),int(operation[3])
        if not 14<=first<=31 or offset!=(first-32)*4:return None
        for register in range(first,32):
            address=target+(register-first)*4
            fragment=instruction(address)
            if fragment is None:return None
            ea=f'u32 ea = ctx->gpr[11] + (u32)(s32)({(register-32)*4});'
            transfer=(f'mem_write32(ctx, ea, (u32)ctx->gpr[{register}]);' if kind=='stw'
                      else f'ctx->gpr[{register}] = mem_read32(ctx, ea);')
            # A fresh external instruction entry starts with prepaid=false.
            # Match the entire instruction, including its only allowed timing
            # epilogue. Substring checks could silently discard extra effects.
            prefix=(f'    ctx->pc = 0x{address:08X}u;\n'
                +f'    if (!cycle_block_prepaid && !dolrecomp_charge_precise(ctx, 1u, 0x{address:08X}u)) return;\n'
                +f'    ctx->cycle_observation_suffix = cycle_block_prepaid ? {32-register}u : 0u;\n')
            comment=rf'    // {address:08X}: {kind} +r{register}, {(register-32)*4}\(r11\)\n'
            body=f'    {{\n        {ea}\n        {transfer}\n    }}\n'
            refund=('\n    if (cycle_block_prepaid &&\n'
                +'        ctx->cycle_deadline_budget > 0 &&\n'
                +'        (s64)ctx->cycle_observation_suffix > ctx->cycle_deadline_budget) {\n'
                +'        ctx->downcount += (s64)ctx->cycle_observation_suffix;\n'
                +'        cycle_block_prepaid = false;\n    }\n')
            if re.fullmatch(re.escape(prefix)+comment+re.escape(body+refund)+r'bwslow_\d+_\d+: ;\n?',fragment) is None:
                return None
        address=target+(32-first)*4
        fragment=instruction(address)
        if fragment is None:return None
        expected=(f'    ctx->pc = 0x{address:08X}u;\n'
            +f'    if (!cycle_block_prepaid && !dolrecomp_charge_precise(ctx, 1u, 0x{address:08X}u)) return;\n'
            +f'    // {address:08X}: blr\n    {{\n'
            +'        u32 target = ctx->lr & ~3u;\n        bool ctr_ok = true;\n        bool cr_ok = true;\n'
            +'        if (ctr_ok && cr_ok) {\n            ctx->pc = target;\n'
            +f'            goto return_dispatch_{chunk.start:08X};\n        }}\n    }}\n')
        if re.fullmatch(re.escape(expected)+r'(?:bwend_\d+: ;\n)?',fragment) is None:return None
        return first,kind
    def inline_gpr(self,text):
        text=super().inline_gpr(text)
        pattern=re.compile(
            r'            ctx->lr = 0x([0-9A-F]{8})u;\n'
            r'            ctx->pc = 0x([0-9A-F]{8})u;\n'
            r'            /\* bluewake: _savegpr/_restgpr inline [^\n]*\*/\n'
            r'            if \(bw_direct_call_ready\(ctx\)\) \{\n'
            r'            if \(ctx->downcount - (\d+) > -\(s64\)DOLRECOMP_C_LOOP_CYCLE_BUDGET\) \{\n'
            r'                ctx->downcount -= (\d+);\n'
            r'((?:                [^\n]*\n)*?)'
            r'                ctx->pc = 0x\1u;\n'
            r'                if \(ctx->downcount <= -\(s64\)DOLRECOMP_C_LOOP_CYCLE_BUDGET \|\| ctx->exception != 0u \|\|\n'
            r'                    \(ctx->cycle_budget > 0 && ctx->downcount <= -ctx->cycle_budget\) \|\|\n'
            r'                    !bw_direct_call_ready\(ctx\)\)\n'
            r'                    return;\n'
            r'                goto label_\1;\n'
            r'            }\n            }\n'
            r'            ctx->pc = 0x\2u;\n            return;\n')
        def replay(m):
            ret,target,room,cycles,body=m.groups()
            frame=re.fullmatch(r'                const u32 frame = ctx->gpr\[(1|11)\];\n(.*)',body,re.S)
            if frame is None:raise ValueError('Unknown GPR frame shape')
            accesses=[]
            for line in frame[2].splitlines():
                if not line.strip():continue
                if line=='                ctx->cycle_observation_suffix = 0u;':continue
                load=re.fullmatch(r'                ctx->gpr\[(\d+)\] = mem_read32\(ctx, frame \+ \(u32\)\(s32\)\((-\d+)\)\);',line)
                store=re.fullmatch(r'                mem_write32\(ctx, frame \+ \(u32\)\(s32\)\((-\d+)\), (?:\(u32\))?ctx->gpr\[(\d+)\]\);',line)
                if load:accesses.append((int(load[1]),int(load[2])))
                elif store:accesses.append((int(store[2]),int(store[1])))
                else:raise ValueError('Unsupported GPR frame statement: '+repr(line))
            first=32-int(room)
            if not 14<=first<=31 or int(cycles)!=int(room)+1 or accesses!=[(i,(i-32)*4) for i in range(first,32)]:
                raise ValueError('Noncanonical GPR transfer')
            return (f'            if (!(s.downcount - {room} > -s.budget) || !gx_silent(&s,0x{target}u)) return 0;\n'
                +f'            lr = 0x{ret}u;\n            s.downcount -= {cycles};\n'+body
                +f'            if (!gx_silent(&s,0x{ret}u)) return 0;\n            goto label_{ret};\n')
        return pattern.sub(replay,text)

def adapt_runtime(text):
    old='#include "native_replay.h"\n'
    if text.count(old)!=1:raise ValueError('Replay include changed')
    text=text.replace(old,old+'#include "gcnllr/memory_access.h"\n')
    old='return cpu->exception == 0u && g_mem_write_journal == NULL && !g_ppc_guest_aliases_overlap_mem1 &&'
    new='''return bw_host_quiet(cpu) &&
           bw_host_skip_fast != NULL && bw_host_skip_fast->simple && !bw_host_skip_verify &&
           bw_gather_pipe_length < BW_GATHER_PIPE_BATCH &&
           cpu->exception == 0u && g_mem_write_journal == NULL && !g_ppc_guest_aliases_overlap_mem1 &&'''
    if text.count(old)!=1:raise ValueError('Native transaction entry changed')
    text=text.replace(old,new)
    edge=re.compile(r'(GX_RUN bool gx_silent\(const GxRun\* s, u32 address\) \{\n)(.*?)(\n\})',re.S)
    found=edge.search(text)
    expected='    return bw_edge_filter_enabled && bw_edge_watch_ready && bw_host_quiet(s->cpu) && bw_edge_unwatched(address);'
    if found is None or found[2]!=expected:raise ValueError('Native edge contract changed')
    text=edge.sub(lambda m:m[1]+'    return gx_live(s) && bw_edge_filter_enabled && bw_edge_watch_ready &&\n'
        +'           bw_host_skip_fast != NULL && bw_host_skip_fast->simple && !bw_host_skip_verify &&\n'
        +'           bw_direct_call_ready(s->cpu,address) && bw_edge_unwatched(address);'+m[3],text,count=1)
    old='GX_RUN bool gx_pipe_address(u32 address) {\n    return (address & 0x40000000u) != 0u && (address & ~0x1Fu) == 0xCC008000u;\n}'
    new='''GX_RUN bool gx_pipe_address(const GxRun* s,u32 address,u32 size) {
    return (address & 0x40000000u) != 0u && (address & ~0x1Fu) == 0xCC008000u &&
           get_ram_ptr(s->cpu,address,size,NULL)==NULL;
}'''
    if text.count(old)!=1 or text.count('gx_pipe_address(address)')!=2:
        raise ValueError('FIFO span contract changed')
    text=text.replace(old,new).replace('gx_pipe_address(address)','gx_pipe_address(s,address,size)')
    old='GX_RUN void gx_commit(GxRun* s) {'
    new='''GX_RUN bool gcn_gx_can_commit(const GxRun* s) {
    return s->pipe_length < BW_GATHER_PIPE_BATCH &&
           bw_gather_pipe_length < BW_GATHER_PIPE_BATCH-s->pipe_length;
}
GX_RUN void gx_commit(GxRun* s) {'''
    if text.count(old)!=1:raise ValueError('Commit contract changed')
    text=text.replace(old,new)
    old='GX_RUN bool gx_ram(const GxRun* s, u32 address, u32 size) { return address - GC_RAM_BASE <= s->ram_size - size; }'
    new='''GX_RUN bool gx_ram(const GxRun* s, u32 address, u32 size) {
    return size <= s->ram_size && address >= GC_RAM_BASE &&
           address - GC_RAM_BASE <= s->ram_size - size &&
           !gcn_native_memory_pending_range(address-GC_RAM_BASE,size);
}'''
    if text.count(old)!=1:raise ValueError('Native transaction memory contract changed')
    return text.replace(old,new)


class PlanReplay(ReplayGen):
    """Locate prepared chunks from metadata, independent of a game's base."""
    def __init__(self,originals,view,plan):
        super().__init__(view)
        self.originals,self.view,self.plan=originals,view,plan
        self.sources={};self.source_inputs={}
        for name in plan['source_chunks']:
            start=int(re.search(r'_([0-9A-F]{8})\.c$',name)[1],16)
            if start in self.sources:raise ValueError('Duplicate SDK chunk base')
            self.sources[start]=name
        self.starts=sorted(self.sources)
    def chunk(self,address):
        position=bisect.bisect_right(self.starts,address)-1
        if position<0:raise LookupError('No source chunk for SDK address')
        start=self.starts[position]
        if address-start>=self.plan['chunk_bytes']:raise LookupError('SDK address outside prepared chunk')
        if start not in self.chunks:
            name=self.sources[start];source=self.originals/name
            if digest(source)!=self.plan['source_chunks'][name]:raise ValueError('Original SDK chunk differs from attested plan: '+name)
            self.source_inputs[str(source.resolve())]=digest(source)
            _write(self.view/'chunks_dol'/name,normalize_view(source.read_text(encoding='utf-8')))
            self.chunks[start]=gen.Chunk(self.view,start)
        return self.chunks[start]

def prepare(originals,out,plan_path,expected_dol_sha256):
    """Fresh private artifacts; original sources are strictly read-only."""
    originals,out,plan_path=map(lambda p:Path(p).resolve(),(originals,out,plan_path))
    if out.exists():raise ValueError('SDK transaction output must be fresh')
    if out==ROOT or out.is_relative_to(ROOT):raise ValueError('Generated SDK bodies must stay outside source control')
    plan=read_plan(plan_path,expected_dol_sha256)
    out.mkdir(parents=True)
    lowering=PlanReplay(originals,out/'view',plan)
    pieces=[];listing=[];operations=[]
    for row in plan['functions']:
        native=gen.Native(row['name'],row['entry'],[tuple(r) for r in row['ranges']],
            {int(site,0):targets for site,targets in row.get('indirect',{}).items()})
        emitted=lowering.generate(native)
        if emitted.count('gx_commit(&s);')!=1:raise ValueError('Unsupported SDK publication shape')
        pieces.append(emitted.replace('gx_commit(&s);',
            'if (!gcn_gx_can_commit(&s)) return gx_decline(&s);\n    gx_commit(&s);'))
        entry=native.entry
        listing.append(f'    X(0x{entry:08X}u, gxn_{entry:08X}, "{native.name}", {entry:08X})')
        operations.append({'name':native.name,'entry':entry,'chunk':lowering.chunk(entry).path.name,
                           'blocks':native.blocks,'boundaries':sorted(native.boundaries)})
    _write(out/'native_gx_gen.inc','\n'.join(pieces))
    _write(out/'native_gx_list.h','#ifndef BLUEWAKE_NATIVE_GX_LIST_H\n#define BLUEWAKE_NATIVE_GX_LIST_H\n'
        +'#define GX_NATIVES(X) \\\n'+' \\\n'.join(listing)+'\n#endif\n')
    header='''#ifndef GCNLLR_GRAPHICS_CALLS_H
#define GCNLLR_GRAPHICS_CALLS_H
#include "core/cpu.h"
#include "native_gx_list.h"
#ifndef GCNLLR_NATIVE_GRAPHICS_TRANSACTIONS
#define GCNLLR_NATIVE_GRAPHICS_TRANSACTIONS 0
#endif
extern int bluewake_native_gx_enabled;
extern int bluewake_native_gate_enabled;
int bluewake_native_gx(CPUState*,u32);
void bluewake_native_gx_report(void);
#define GX_DECLARE(entry,native,name,digits) int bluewake_native_gx_##digits(CPUState*);
GX_NATIVES(GX_DECLARE)
#undef GX_DECLARE
#endif
'''
    _write(out/'native_gx.h',header)
    _write(out/'gcnllr_graphics_calls.h',header)
    _write(out/'native_gx_run.h',adapt_runtime(RUNTIME.read_text(encoding='utf-8')))
    _write(out/'native_graphics.c',KERNEL.read_text(encoding='utf-8'))
    inputs={str(p.resolve()):digest(p) for p in (Path(__file__),BACKEND,RUNTIME,KERNEL,plan_path)}
    inputs.update(lowering.source_inputs)
    outputs={str(p.relative_to(out)):digest(p) for p in out.iterdir() if p.is_file()}
    receipt={'schema':1,'adapter_sha256':digest(Path(__file__)),'plan':_identity(plan_path),
        'dol_sha256':expected_dol_sha256,'directory':str(out),'inputs':inputs,
        'outputs':outputs,'operations':operations,
        'qualification':'Generated only; original/native and built route/performance checks required'}
    write_json(out/'native-graphics.json',receipt)
    return receipt

def hook(text,name,receipt):
    selected=[r for r in receipt['operations'] if r['chunk']==name]
    if not selected:return text
    include='#include "../generated.h"\n'
    if text.count(include)!=1:raise ValueError('SDK hook header changed')
    if '/* gcnllr: native SDK transaction */' in text:raise ValueError('SDK source already hooked')
    text=text.replace(include,include+'#include "gcnllr_graphics_calls.h"\n',1)
    start=int(re.search(r'_([0-9A-F]{8})\.c$',name)[1],16)
    for row in selected:
        entry=row['entry'];label=f'\nlabel_{entry:08X}:\n'
        if text.count(label)!=1:raise ValueError('SDK entry label missing or duplicated')
        injected=(label+'/* gcnllr: native SDK transaction */\n#if GCNLLR_NATIVE_GRAPHICS_TRANSACTIONS\n'
            +f'    if (bluewake_native_gx_{entry:08X}(ctx)) goto return_dispatch_{start:08X};\n#endif\n')
        text=text.replace(label,injected,1)
    return text

def verify(receipt):
    if receipt.get('schema')!=1 or receipt.get('adapter_sha256')!=digest(Path(__file__)):
        raise ValueError('SDK adapter changed; prepare original sources again')
    for name,sha in receipt['inputs'].items():
        if digest(Path(name))!=sha:raise ValueError('SDK preparation input changed: '+name)
    out=Path(receipt['directory'])
    expected={'native_gx_gen.inc','native_gx_list.h','native_gx.h','gcnllr_graphics_calls.h',
              'native_gx_run.h','native_graphics.c'}
    if set(receipt['outputs'])!=expected:raise ValueError('SDK preparation output set changed')
    for name,sha in receipt['outputs'].items():
        if Path(name).name!=name or digest(out/name)!=sha:raise ValueError('SDK preparation output changed: '+name)
    plan_path=Path(receipt['plan']['path'])
    if digest(plan_path)!=receipt['plan']['sha256']:raise ValueError('SDK operation plan changed')
    plan=read_plan(plan_path,receipt['dol_sha256'])
    expected=[(row['name'],row['entry']) for row in plan['functions']]
    if [(row['name'],row['entry']) for row in receipt['operations']]!=expected:
        raise ValueError('SDK operation entry catalog changed')
    for row in receipt['operations']:
        name=row['chunk'];match=re.search(r'_([0-9A-F]{8})\.c$',name)
        if name not in plan['source_chunks'] or match is None or not 0<=row['entry']-int(match[1],16)<plan['chunk_bytes']:
            raise ValueError('SDK operation chunk mapping changed')
