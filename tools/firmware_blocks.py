# SPDX-License-Identifier: GPL-3.0-or-later
"""Prepare native blocks using pinned BlueWake's block and RAM passes.

Retains the original instruction path for partial budgets and deadline refunds.
The reference preparation retains every PC; lean modes store PC at observations
and exits. Lean memory also removes redundant RAM-only observation bookkeeping.
This is static preparation, with no runtime decoder or generated host code.
"""
from __future__ import annotations
import copy
import hashlib
import importlib.util
import json
from pathlib import Path
from common import ROOT,digest,write_json

MARK='/* gcnllr: PC-preserving prepaid blocks with exact refund continuations */\n'
LEAN_MARK='/* gcnllr: native prepaid blocks; PC preserved at observations and exits */\n'
MEMORY_MARK='/* gcnllr: native prepaid blocks with observed lean RAM and deadlines */\n'


def prepared_copy(parts,n,slow_label):
    """Adapted from BlueWake fast_blocks.py::lean_copy, preserving every PC.

    A refund returns to the original next instruction with prepaid=false, just
    as the unspecialized body does. Reject every other prepaid-state mutation.
    """
    helper=donor()
    out=[]
    for k,(marker,code) in enumerate(parts):
        out.extend(line for line in marker if helper.PC.match(line))
        i=0
        while i<len(code):
            if code[i:i+len(helper.REFUND)]==helper.REFUND:
                if any(line.strip() for line in code[i+len(helper.REFUND):]):return None
                out.extend([
                    '    if (ctx->cycle_deadline_budget > 0 &&',
                    '        (s64)ctx->cycle_observation_suffix > ctx->cycle_deadline_budget) {',
                    '        ctx->downcount += (s64)ctx->cycle_observation_suffix;',
                    '        cycle_block_prepaid = false;',
                    f'        goto {slow_label(k+1)};',
                    '    }'])
                i+=len(helper.REFUND);continue
            line=helper.SUFFIX.sub(r'\1',code[i])
            if 'cycle_block_prepaid' in line:return None
            if not helper.LABEL.match(line):out.append(line)
            i+=1
    out.append(f'    goto bwend_{n};')
    return out


_donor=None
_lean_donor=None
def donor():
    global _donor
    if _donor is None:
        path=ROOT/'third_party/bluewake/scripts/windows/fast_blocks.py'
        spec=importlib.util.spec_from_file_location('gcnllr_pinned_prepaid_blocks',path)
        module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
        # Use its stable parser/labels, with our explicitly PC-preserving copy.
        # This private module is used serially; no process-wide donor mutation.
        module.lean_copy=prepared_copy
        _donor=module
    return _donor


def transform(source,*,lean=False,memory=False):
    lean=lean or memory
    global _lean_donor
    if lean and _lean_donor is None:
        path=ROOT/'third_party/bluewake/scripts/windows/fast_blocks.py'
        spec=importlib.util.spec_from_file_location('gcnllr_native_prepaid_blocks',path)
        _lean_donor=importlib.util.module_from_spec(spec);spec.loader.exec_module(_lean_donor)
    helper=_lean_donor if lean else donor()
    mark=MEMORY_MARK if memory else LEAN_MARK if lean else MARK
    if mark in source:return source,0
    if any(m in source for m in (MARK,LEAN_MARK,MEMORY_MARK) if m!=mark):raise ValueError('Input already prepared with a different block contract')
    if helper.MARK in source or helper.LEAN_MARK in source:
        raise ValueError('Input already prepared with a different block contract')
    if helper.INCLUDE not in source:raise ValueError('Missing generated header include')
    lines=source.split('\n');heads=[i for i,line in enumerate(lines) if helper.FUNCTION.match(line)]
    if not heads:return source,0
    result=lines[:heads[0]];blocks=0
    for index,start in enumerate(heads):
        stop=heads[index+1] if index+1<len(heads) else len(lines)
        end=stop-1
        while end>start and lines[end]!='}':end-=1
        # No title-specific reserved ranges or SDK addresses enter this pass.
        body,count=helper.transform_function(lines[start:end+1],certified=(),lean=True)
        result.extend(body);result.extend(lines[end+1:stop]);blocks+=count
    text='\n'.join(result)
    if blocks:text=text.replace(helper.INCLUDE,helper.INCLUDE+mark,1)
    if blocks and memory:
        # Use the actual pinned passes. Our guarded gather header routes owned
        # RAM, aliases, journals and reservations out of line before observing.
        text=text.replace(mark,helper.LEAN_MARK,1)
        for name in ('lean_memory','lean_deadlines'):
            path=ROOT/f'third_party/bluewake/scripts/windows/{name}.py'
            spec=importlib.util.spec_from_file_location('gcnllr_'+name,path)
            module=importlib.util.module_from_spec(spec);spec.loader.exec_module(module)
            text,_=module.transform(text)
        text=text.replace(helper.LEAN_MARK,mark,1)
    return text,blocks


def prepare(work,generated,parent):
    generated=generated.resolve();base=generated.parents[1]
    parent_path=base/'firmware-native.json'
    helper_path=ROOT/'third_party/bluewake/scripts/windows/fast_blocks.py'
    policy={'mode':'prepaid-pc-refund-v1','generator':digest(Path(__file__)),
        'donor_parser':digest(helper_path),'donor_pool':digest(helper_path.with_name('chunk_pool.py')),
        'parent_receipt_sha256':digest(parent_path)}
    identity=copy.deepcopy(parent['identity']);identity['block_preparation']=policy
    key=hashlib.sha256(json.dumps(identity,sort_keys=True).encode()).hexdigest()[:16]
    destination=work/'recompcore-system'/('prepared-firmware-'+key)
    stamp=destination/'firmware-native.json'
    if stamp.is_file():
        record=json.loads(stamp.read_text())
        if record.get('identity')!=identity or not record.get('outputs'):raise ValueError('Prepared firmware identity differs')
        for name,sha in record['outputs'].items():
            path=(destination/name).resolve();path.relative_to(destination.resolve())
            if digest(path)!=sha:raise ValueError('Prepared firmware output differs: '+name)
        return destination/'native/generated'
    if destination.exists():raise ValueError('Incomplete preparation; retain/audit it before retrying')
    destination.mkdir(parents=True)
    outputs={};counts={}
    for name,sha in parent['outputs'].items():
        source=(base/name).resolve();source.relative_to(base)
        target=(destination/name).resolve();target.relative_to(destination.resolve())
        if digest(source)!=sha:raise ValueError('Parent changed during block preparation')
        data=source.read_bytes()
        if source.suffix=='.c' and source.parent.name=='chunks':
            converted,count=transform(data.decode('utf-8'))
            data=converted.encode('utf-8');counts[name]=count
        target.parent.mkdir(parents=True,exist_ok=True);target.write_bytes(data);outputs[name]=digest(target)
    if not sum(counts.values()):raise ValueError('No eligible native blocks; no optimization claim')
    if digest(parent_path)!=policy['parent_receipt_sha256']:raise ValueError('Parent receipt changed during preparation')
    record=copy.deepcopy(parent);record.update(identity=identity,outputs=outputs,
        preparation={'policy':policy,'parent_generated':str(generated),'parent_receipt':str(parent_path),
            'blocks':sum(counts.values()),'by_file':counts,
            'contract':'Every PC store retained; exact original slow/refund continuation; native source only'},
        native_execution='unverified derived static bodies')
    write_json(stamp,record)
    print('Prepared PC-preserving native blocks:',sum(counts.values()),flush=True)
    return destination/'native/generated'
