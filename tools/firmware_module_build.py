# SPDX-License-Identifier: GPL-3.0-or-later
"""Build BIOS and a prepared title in one native CPU/MEM1 module.

Uses verified original firmware and the normal anchored DOL/REL producer.
No historical object archive, preinitialized RAM or donor title startup is used.
"""
from __future__ import annotations
import argparse
import json
from pathlib import Path
import re
import shutil
from common import ROOT,digest,run,write_json,work_root
from aurora_build import compiler_environment
from firmware_module import prepare
from recompcore_build import firmware_identity,configured_tools
import native_rels


def attachment(out:Path,rels:Path|None,generated:Path,runtime:Path,*,local_services=False)->str:
    sources=[generated/name for name in ('module-export.c','semantic-cpu_interpreter_float.c',
                                       'semantic-cpu_interpreter_integer.c')]
    sources+=sorted((generated/'chunks').glob('*.c'))
    quote=lambda p:'"'+str(p).replace('\\','/').replace('"','\\"')+'"'
    text=('include('+quote(rels/'attach.cmake')+')\n' if rels else '')+'function(gcnllr_attach_firmware)\n'
    text+='  set(_target "g${GAME_ID}_recomp")\n'
    text+='  if(NOT BLUEWAKE_FIXED_CPU OR NOT BLUEWAKE_FIXED_MEM1 OR NOT BLUEWAKE_GATHER_PIPE)\n'
    text+='    message(FATAL_ERROR "Native BIOS requires the fixed CPU/MEM1 and gather pipeline")\n  endif()\n'
    text+='  if(NOT CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")\n'
    text+='    message(FATAL_ERROR "Native BIOS requires the supported GNU/Clang C backend")\n  endif()\n'
    text+='  target_sources(${_target} PRIVATE\n'+''.join('    '+quote(p)+'\n' for p in sources)+'  )\n'
    include=';'.join(p.as_posix() for p in (generated,ROOT/'include',runtime/'src/core'))
    for source in sources:
        # Target definitions precede these options. Firmware uses physical
        # MEM1, while the title retains its prepared storage layout. Native
        # operation helpers resolve memory through CPUState's physical limit.
        options=['-UDOLRECOMP_CPU_HEADER','-DDOLRECOMP_CPU_HEADER="gcnllr/recompcore_cpu.h"',
                 '-UBW_GUEST_MEM1','-UBW_GUEST_MEM1_SIZE',
                 '-UBLUEWAKE_DIRECT_CALLS','-UBLUEWAKE_EDGE_FILTER','-ffp-contract=off']
        if not source.name.startswith('semantic-'):
            options+=['-DBW_GUEST_MEM1=bw_guest_mem1','-DBW_GUEST_MEM1_SIZE=0x01800000u',
                      '-include',str(generated/'module-caller.h')]
        if local_services and source.name=='module-export.c':
            options+=['$<$<AND:$<C_COMPILER_ID:Clang>,$<PLATFORM_ID:Windows>>:-flto=thin>','-O3']
        text+='  set_source_files_properties('+quote(source)+' PROPERTIES\n'
        text+='    INCLUDE_DIRECTORIES '+quote(include)+'\n'
        text+='    COMPILE_OPTIONS '+quote(';'.join(options))+'\n  )\n'
    return text+'endfunction()\ncmake_language(DEFER CALL gcnllr_attach_firmware)\n'


def build(work:Path,composite:Path,rels:Path,firmware:Path,out:Path,directory:Path,
          game_id:str,jobs:int=1,blocks:str='reference')->Path:
    paths=[p.resolve() for p in (work,composite,rels,firmware,out,directory)]
    work,composite,rels,firmware,out,directory=paths
    if jobs<1 or blocks not in ('reference','prepared','lean','lean-memory','behaviour','behaviour-memory') or not re.fullmatch('[A-Z0-9]{6}',game_id):
        raise ValueError('Invalid native module build selection')
    if out.exists() or directory.exists():raise ValueError('Use fresh immutable native module output/build directories')
    if any(p==ROOT or p.is_relative_to(ROOT) for p in (out,directory)):
        raise ValueError('Generated module outputs must remain outside the source checkout')
    parent=firmware_identity(firmware)
    if parent.get('caller_services') or parent.get('identity',{}).get('block_preparation'):
        raise ValueError('Pass the verified original firmware generation')
    rel_path=rels/'native-rels.json';receipt=json.loads(rel_path.read_text())
    native_rels.verify_prepared(composite,rels,work,receipt)
    policy=native_rels.prepared_memory_policy(receipt,rels)
    if policy is None:raise ValueError('Native BIOS module needs anchored normal producer provenance')
    env=compiler_environment(work);cmake=shutil.which('cmake',path=env['PATH'])
    if not cmake:raise ValueError('CMake is required')
    # Generate the ordinary title configuration first, without modifying its
    # preparation or cache. Our separate build adds firmware sources afterward.
    command,configuration=native_rels.configure_command(cmake,composite,rels,work,directory,receipt,game_id,env)
    out.mkdir(parents=True)
    runtime=work/'dependencies/recompcore/GXRuntime';generated=out/'generated'
    proof=prepare(firmware,generated,sorted(p.name for p in (firmware/'chunks').glob('*.c')),
                  runtime,complete=True,prepared=blocks=='prepared',lean=blocks=='lean',memory=blocks in ('lean-memory','behaviour-memory'),behaviour=blocks in ('behaviour','behaviour-memory'))
    attach=out/'attach.cmake';attach.write_text(attachment(out,rels,generated,runtime))
    key='-DCMAKE_PROJECT_TOP_LEVEL_INCLUDES='
    command=[key+str(attach) if str(arg).startswith(key) else arg for arg in command]
    own={str(p):digest(p) for p in (Path(__file__),ROOT/'tools/firmware_module.py',
                                   ROOT/'include/gcnllr/firmware_module.h',attach,rel_path)}
    write_json(out/'preparation.json',{'firmware':proof,'configuration':configuration,'inputs':own,
        'firmware_cpu':'module','firmware_blocks':blocks,'initialization':'none; actual reset boots the shared CPU/MEM1'})
    run(command,env=env,log=out/'configure.log')
    run([cmake,'--build',directory,'--target','g'+game_id+'_recomp','--parallel',str(jobs)],
        env=env,log=out/'build.log')
    native_rels.verify_prepared(composite,rels,work,receipt)
    if firmware_identity(firmware)!=parent:raise ValueError('Original firmware identity changed during build')
    for name,sha in {**own,**proof['inputs'],**proof['outputs']}.items():
        if digest(Path(name))!=sha:raise ValueError('Native BIOS module source changed: '+name)
    binaries=[directory/('g'+game_id+'_recomp'+suffix) for suffix in ('.dll','.so','.dylib')]
    found=[p for p in binaries if p.is_file()]
    if len(found)!=1:raise ValueError('Missing/ambiguous built native CPU module')
    binary=found[0];tools=configured_tools(directory,env,languages=('C',))
    result=out/'built.json'
    write_json(result,{'module':str(binary),'sha256':digest(binary),'firmware':proof,
        'configuration':{'cpu_memory':policy['mode'],'firmware_cpu':'module','firmware_blocks':blocks},
        'source_inputs':own,'title_configuration':configuration,
        'tools':{str(p):digest(p) for p in tools},'preparation':{'path':str(out/'preparation.json'),
            'sha256':digest(out/'preparation.json')},
        'qualification':'Normal source build; real reset/controller/gameplay/audio qualification required'})
    return result


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('composite','rels','firmware-native','out','build-directory','work-root'):
        p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--game-id',required=True);p.add_argument('--jobs',type=int,default=1)
    p.add_argument('--blocks',choices=('reference','prepared','lean','lean-memory','behaviour','behaviour-memory'),default='reference')
    a=p.parse_args()
    print(build(work_root(a.work_root),a.composite,a.rels,a.firmware_native,a.out,
                a.build_directory,a.game_id,a.jobs,a.blocks))


if __name__=='__main__':main()
