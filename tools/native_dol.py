# SPDX-License-Identifier: MIT
"""Adapt fresh prepared DOL sources without first compiling a donor executable.

The source-only producer receipt must identify the complete incoming composite
tree. Original DOL bytes, including unchanged bodies, remain private and are
retained for reproducible regeneration. This is source provenance, not runtime
qualification or a claim that every generated PC has been exercised.
"""
from __future__ import annotations
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import stat
from common import digest,write_json
from native_module_system import resolve
import native_module_system
import native_graphics


def linked(path:Path)->bool:
    # Windows junctions are reparse points but not symlinks on Python3.10.
    return path.is_symlink() or bool(getattr(path.lstat(),'st_file_attributes',0)&getattr(stat,'FILE_ATTRIBUTE_REPARSE_POINT',0x400))


def inventory(root:Path)->dict[str,str]:
    """The generated composite layout is shallow; never walk arbitrary trees."""
    result={}
    for path in sorted(root.iterdir()):
        if linked(path):raise ValueError('Generated source contains a link')
        if path.is_file():result[path.name]=digest(path)
        elif path.is_dir() and path.name.startswith('chunks_'):
            for child in sorted(path.iterdir()):
                if linked(child) or not child.is_file():raise ValueError('Unexpected generated chunk layout')
                result[child.relative_to(root).as_posix()]=digest(child)
        else:raise ValueError('Unexpected generated composite directory: '+path.name)
    if not result:raise ValueError('Empty generated composite')
    return result


def tree_digest(files:dict[str,str])->str:
    total=hashlib.sha256()
    for name,sha in sorted(files.items()):total.update((sha+' '+name+'\n').encode())
    return total.hexdigest()


def producer_identity(path:Path)->tuple[dict,str]:
    data=path.read_bytes()
    return json.loads(data.decode('utf-8')),hashlib.sha256(data).hexdigest()


def original_dol(files:dict[str,str])->dict[str,str]:
    rows={}
    for name,sha in files.items():
        relative=Path(name)
        if relative.parent.as_posix()!='chunks_dol':continue
        if relative.suffix!='.c':raise ValueError('Expected source-only DOL C bodies')
        rows[relative.name]=sha
    if not rows:raise ValueError('Missing generated DOL C bodies')
    return rows


def prepare(composite:Path,out:Path,producer_receipt:Path,*,graphics_plan:Path|None=None,dol_sha256:str|None=None)->dict:
    composite=composite.resolve();out=out.resolve();producer_receipt=producer_receipt.resolve()
    selection=None
    if graphics_plan is not None:
        graphics_plan=graphics_plan.resolve()
        native_graphics.read_plan(graphics_plan,dol_sha256)
        selection={'plan':{'path':str(graphics_plan),'sha256':digest(graphics_plan)},'dol_sha256':dol_sha256}
    elif dol_sha256 is not None:raise ValueError('DOL identity is only used with a graphics operation plan')
    if out==composite or out.is_relative_to(composite):raise ValueError('Provenance output must be outside the generated tree')
    path=out/'module-system.json'
    if path.exists():
        receipt=json.loads(path.read_text(encoding='utf-8'))
        if Path(receipt['source']).resolve()!=(composite/'chunks_dol'):
            raise ValueError('Different generated composite source')
        if receipt.get('graphics_selection')!=selection:raise ValueError('Different immutable graphics operation selection')
        verify(receipt,out)
        if receipt['input_producer']['path']!=str(producer_receipt):raise ValueError('Different source producer receipt')
        return receipt
    if out.exists():raise FileExistsError('Use a new DOL adaptation directory')
    producer,receipt_identity=producer_identity(producer_receipt)
    incoming=inventory(composite)
    if producer.get('final_digest')!=tree_digest(incoming):raise ValueError('Prepared source differs from its producer receipt')
    dol=original_dol(incoming)
    source=composite/'chunks_dol';pending=[];rows=[];operations={}
    for name,before in sorted(dol.items()):
        current=source/name;original=current.read_bytes()
        if hashlib.sha256(original).hexdigest()!=before:raise ValueError('Generated DOL source changed during preparation')
        body=original.decode('utf-8').replace('\r\n','\n').replace('\r','\n')
        adapted,counts=resolve(body)
        # Keep original bytes/timestamps, including CRLF, for unchanged bodies.
        output=original if adapted==body else adapted.encode('utf-8')
        rows.append({'name':name,'before':before,'after':hashlib.sha256(output).hexdigest(),'operations':counts,
                     'unresolved_sites':adapted.count('ppc_fallback_instruction(')})
        pending.append((current,output))
        for name,count in counts.items():operations[name]=operations.get(name,0)+count
    # Validate everything before creating backups or mutating any guest body.
    if inventory(composite)!=incoming:raise ValueError('Generated source changed during preparation')
    if digest(producer_receipt)!=receipt_identity:raise ValueError('Source producer receipt changed during preparation')
    out.mkdir(parents=True)
    for current,_ in pending:
        backup=out/'original'/current.name;backup.parent.mkdir(exist_ok=True)
        shutil.copyfile(current,backup)
        if digest(backup)!=incoming[current.relative_to(composite).as_posix()]:raise ValueError('Source changed while preserving original')
    if inventory(composite)!=incoming:raise ValueError('Generated source changed while preserving originals')
    if digest(producer_receipt)!=receipt_identity:raise ValueError('Source producer receipt changed during preparation')
    graphics=None
    if selection is not None:
        graphics=native_graphics.prepare(out/'original',out/'graphics',graphics_plan,dol_sha256)
        if graphics['plan']!=selection['plan']:raise ValueError('Graphics plan changed during preparation')
        for index,(current,output) in enumerate(pending):
            body=output.decode('utf-8').replace('\r\n','\n').replace('\r','\n')
            hooked=native_graphics.hook(body,current.name,graphics)
            if hooked!=body:output=hooked.encode('utf-8')
            pending[index]=(current,output)
            rows[index]['after']=hashlib.sha256(output).hexdigest()
        native_graphics.verify(graphics)
    for current,output in pending:
        if digest(current)!=dol[current.name]:raise ValueError('Generated DOL source changed before adaptation')
        if current.read_bytes()!=output:current.write_bytes(output)
    expected={**incoming,**{'chunks_dol/'+row['name']:row['after'] for row in rows}}
    if inventory(composite)!=expected:raise ValueError('Generated source changed during adaptation')
    receipt={'schema':1,'source':str(source),'generator':digest(Path(__file__)),
        'system_adapter':digest(Path(native_module_system.__file__)),
        'system_codegen':digest(Path(__file__).with_name('native_system.py')),
        'input_producer':{'path':str(producer_receipt),'sha256':receipt_identity},
        'incoming_composite':incoming,'incoming_digest':tree_digest(incoming),
        'files':rows,'operations':operations,
        'qualification':'Fresh source adaptation only; native build and actual execution required'}
    if graphics is not None:receipt.update(graphics_selection=selection,native_graphics=graphics)
    if digest(producer_receipt)!=receipt_identity:raise ValueError('Source producer receipt changed during preparation')
    write_json(path,receipt);verify(receipt,out)
    return receipt


def verify(receipt:dict,out:Path):
    if receipt.get('schema')!=1:raise ValueError('Unknown DOL adaptation receipt')
    source=Path(receipt['source'])
    for path,expected in [(Path(__file__),receipt['generator']),
                          (Path(native_module_system.__file__),receipt['system_adapter']),
                          (Path(__file__).with_name('native_system.py'),receipt['system_codegen']),
                          (Path(receipt['input_producer']['path']),receipt['input_producer']['sha256'])]:
        if digest(path)!=expected:raise ValueError('DOL producer identity changed: '+str(path))
    incoming=receipt['incoming_composite'];producer,_=producer_identity(Path(receipt['input_producer']['path']))
    if tree_digest(incoming)!=receipt['incoming_digest'] or receipt['incoming_digest']!=producer.get('final_digest'):
        raise ValueError('DOL incoming provenance differs from its producer receipt')
    dol=original_dol(incoming);names=[row['name'] for row in receipt['files']]
    if len(names)!=len(set(names)) or set(names)!=set(dol):raise ValueError('DOL receipt source set changed')
    if linked(source) or {p.name for p in source.iterdir() if p.is_file() and not linked(p)}!=set(names):
        raise ValueError('DOL source set changed')
    if any(linked(p) or not p.is_file() for p in source.iterdir()):raise ValueError('Unexpected DOL source layout')
    originals=out/'original'
    if linked(originals) or {p.name for p in originals.iterdir()}!=set(names):raise ValueError('DOL original backup set changed')
    graphics=receipt.get('native_graphics')
    if graphics is not None:
        native_graphics.verify(graphics)
        if receipt.get('graphics_selection')!={'plan':graphics['plan'],'dol_sha256':graphics['dol_sha256']}:
            raise ValueError('DOL graphics selection changed')
    elif 'graphics_selection' in receipt:raise ValueError('Missing prepared graphics operation catalog')
    operations={}
    for row in receipt['files']:
        if Path(row['name']).name!=row['name']:raise ValueError('Invalid DOL basename')
        if row['before']!=dol[row['name']]:raise ValueError('DOL original differs from incoming producer identity')
        if linked(originals/row['name']):raise ValueError('Original DOL backup contains a link')
        if digest(source/row['name'])!=row['after'] or digest(out/'original'/row['name'])!=row['before']:
            raise ValueError('DOL source or original backup changed: '+row['name'])
        adapted,counts=resolve((out/'original'/row['name']).read_text(encoding='utf-8'))
        if graphics is not None:adapted=native_graphics.hook(adapted,row['name'],graphics)
        if (source/row['name']).read_text(encoding='utf-8')!=adapted:raise ValueError('DOL adaptation rules changed')
        if row['operations']!=counts or row['unresolved_sites']!=adapted.count('ppc_fallback_instruction('):
            raise ValueError('DOL adaptation counts changed')
        for name,count in counts.items():operations[name]=operations.get(name,0)+count
    if receipt['operations']!=operations:raise ValueError('DOL operation totals changed')


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--composite',type=Path,required=True)
    parser.add_argument('--out',type=Path,required=True)
    parser.add_argument('--producer-receipt',type=Path,required=True)
    parser.add_argument('--graphics-operations',type=Path,help='Attested title-owned native SDK operation plan; omission retains original CPU bodies')
    parser.add_argument('--dol-sha256',help='Verified original DOL identity for the operation plan')
    args=parser.parse_args();receipt=prepare(args.composite,args.out,args.producer_receipt,
        graphics_plan=args.graphics_operations,dol_sha256=args.dol_sha256)
    print(json.dumps({'files':len(receipt['files']),'operations':receipt['operations'],
                      'unresolved_sites':sum(row['unresolved_sites'] for row in receipt['files'])}),flush=True)


if __name__=='__main__':main()
