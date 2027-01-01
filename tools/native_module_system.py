# SPDX-License-Identifier: MIT
"""Resolve donor composite privileged operations statically, retaining its loop."""
from __future__ import annotations
import argparse
import json
from pathlib import Path
import re
import shutil
import subprocess
from host_compilers import plans, selected_cmake
from common import digest,write_json
from native_system import resolve_system_calls
from aurora_build import compiler_environment
from common import run

CALL=re.compile(r'(?P<indent>^[ \t]*)ppc_fallback_instruction\(ctx, 0x[0-9A-Fa-f]{8}u, 0x[0-9A-Fa-f]{8}u\);',re.MULTILINE)


def resolve(source:str)->tuple[str,dict[str,int]]:
    counts={}
    def replace(match):
        tail='\n'+match['indent']+'return;'
        native,operations=resolve_system_calls(match[0]+tail)
        if not operations:return match[0]
        for name,count in operations.items():counts[name]=counts.get(name,0)+count
        if not native.endswith(tail):raise ValueError('Unexpected native system-call boundary')
        # The donor's existing successor/direct-call test remains in place.
        return native[:-len(tail)]
    return CALL.sub(replace,source),counts


def prepare(source:Path,output:Path,baseline:Path)->dict:
    if not source.is_dir():raise ValueError('Expected the generated DOL chunk directory')
    original=digest(baseline)
    provenance=json.loads((baseline.parent/'BuilderProvenance.json').read_text())
    if original!=provenance['module_sha256']:raise ValueError('Preserved comparison module differs from its provenance')
    receipt=output/'module-system.json'
    prior=json.loads(receipt.read_text()) if receipt.is_file() else None
    if prior:
        for row in prior['files']:
            if digest(source/row['name'])!=row['after']:raise ValueError('Previously adapted source changed')
            backup=output/'original'/row['name']
            if digest(backup)!=row['before']:raise ValueError('Original source backup changed')
            current,_=resolve(backup.read_text(encoding='utf-8'))
            if current!=(source/row['name']).read_text(encoding='utf-8'):raise ValueError('Adaptation rules changed; audit a fresh generation')
        prior['generator']=digest(Path(__file__));write_json(receipt,prior)
        return prior
    command=['rg','-l','-F','ppc_fallback_instruction(',str(source),'--glob','*.c','--max-depth','1']
    found=subprocess.run(command,capture_output=True,text=True)
    if found.returncode not in (0,1):raise RuntimeError(found.stderr)
    changes=[];total={}
    for name in found.stdout.splitlines():
        path=Path(name).resolve();path.relative_to(source.resolve())
        text=path.read_text(encoding='utf-8');native,counts=resolve(text)
        if not counts:continue
        changes.append((path,native,counts))
    rows=[]
    for path,native,counts in changes:
        backup=output/'original'/path.name;backup.parent.mkdir(parents=True,exist_ok=True)
        if backup.exists():raise FileExistsError(backup)
        shutil.copyfile(path,backup);before=digest(path)
        path.write_text(native,encoding='utf-8',newline='\n')
        rows.append({'name':path.name,'before':before,'after':digest(path),'operations':counts})
        for name,count in counts.items():total[name]=total.get(name,0)+count
    result={'source':str(source.resolve()),'baseline':str(baseline.resolve()),'baseline_sha256':original,
            'generator':digest(Path(__file__)),'system_codegen':digest(Path(__file__).with_name('native_system.py')),
            'files':rows,'operations':total,'qualification':'source adaptation only; build and actual execution required'}
    write_json(receipt,result);return result


def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--source',required=True,type=Path)
    p.add_argument('--out',required=True,type=Path);p.add_argument('--baseline',required=True,type=Path)
    p.add_argument('--build-directory',type=Path);p.add_argument('--work-root',type=Path)
    p.add_argument('--jobs',type=int,default=2)
    args=p.parse_args();result=prepare(args.source,args.out,args.baseline)
    print(json.dumps({'changed_files':len(result['files']),'operations':result['operations']}))
    if args.build_directory:
        if not args.work_root or args.jobs<1:p.error('Building needs --work-root and positive --jobs')
        env=compiler_environment(args.work_root);cmake=selected_cmake(env)
        run(plans.build_command(cmake, args.build_directory, args.baseline.stem, jobs=args.jobs),
            env=env,log=args.out/'build.log')
        for row in result['files']:
            if digest(args.source/row['name'])!=row['after']:raise ValueError('Source changed during build')
        module=args.build_directory/args.baseline.name
        write_json(args.out/'built.json',{'module':str(module.resolve()),'sha256':digest(module),
            'adaptation':result,'cmake_cache':digest(args.build_directory/'CMakeCache.txt'),
            'qualification':'built native system operations; actual boot/gameplay required'})


if __name__=='__main__':main()
