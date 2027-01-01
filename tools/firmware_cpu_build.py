# SPDX-License-Identifier: GPL-3.0-or-later
"""Build a BIOS-only AOT CPU module from verified original firmware.

Contains the shared native CPU/physical MEM1, never a title image or initial
RAM capture. The normal machine owner performs real reset and ROM loading.
"""
from __future__ import annotations
import argparse
import json
from pathlib import Path
import shutil
from common import ROOT,digest,run,work_root,write_json
from aurora_build import compiler_environment
from host_compilers import cmake_compiler_args
from recompcore_build import firmware_identity,configured_tools
from firmware_module import prepare
from firmware_module_build import attachment
from native_memory_ownership import prepare as prepare_memory


def build(work:Path,firmware:Path,out:Path,directory:Path,jobs:int=1,blocks:str='reference',native_gx_inline:bool=False,local_services:bool=False,native_calls:bool=False)->Path:
    if blocks not in ('reference','prepared','lean','lean-memory','behaviour','behaviour-memory'):raise ValueError('Unknown native block provider')
    work,firmware,out,directory=(p.resolve() for p in (work,firmware,out,directory))
    if jobs<1 or out.exists() or directory.exists():raise ValueError('Use fresh output/build directories and positive jobs')
    if any(p==ROOT or p.is_relative_to(ROOT) for p in (out,directory)):
        raise ValueError('Keep generated BIOS code outside the checkout')
    parent=firmware_identity(firmware)
    if parent.get('stage')!='complete' or parent.get('caller_services') or parent.get('identity',{}).get('block_preparation'):
        raise ValueError('Use the verified original complete firmware generation')
    donor=ROOT/'third_party/bluewake';dependency=work/'dependencies/recompcore';runtime=dependency/'GXRuntime'
    pins=json.loads((ROOT/'donors.lock.json').read_text())
    import subprocess
    if subprocess.check_output(['git','-C',str(donor),'rev-parse','HEAD'],text=True).strip()!=pins['bluewake']['commit']:
        raise ValueError('BlueWake differs from the framework pin')
    lock=json.loads((donor/'config/dependencies.lock.json').read_text())
    expected=next(row['sha'] for row in lock['dependencies'] if row['id']=='recompcore')
    if subprocess.check_output(['git','-C',str(dependency),'rev-parse','HEAD'],text=True).strip()!=expected:
        raise ValueError('RecompCore differs from its pin')
    # The shared native toolchain (MinGW-w64 GCC on Windows) builds the module,
    # as it builds the host that loads it; CC may name another GNU/Clang C compiler.
    env=compiler_environment(work);cmake=shutil.which('cmake',path=env['PATH'])
    cc=shutil.which(env.get('CC','cc'),path=env['PATH']);ninja=shutil.which('ninja',path=env['PATH'])
    if not all((cmake,cc,ninja)):raise ValueError('The supported CMake, GNU/Clang C compiler and Ninja tools are required')
    clang=Path(cc).stem.lower().startswith('clang')
    out.mkdir(parents=True);generated=out/'generated'
    memory=prepare_memory(runtime/'include/core/cpu.h',donor/'cmake/composite',out/'memory')
    proof=prepare(firmware,generated,sorted(p.name for p in (firmware/'chunks').glob('*.c')),runtime,
                  complete=True,prepared=blocks=='prepared',lean=blocks=='lean',memory=blocks in ('lean-memory','behaviour-memory'),behaviour=blocks in ('behaviour','behaviour-memory'),native_gx_inline=native_gx_inline,local_services=local_services,native_calls=native_calls)
    local=None
    if local_services:
        from firmware_local_services import prepare as prepare_services
        local=prepare_services(firmware,out/'local-services')
    attach=out/'attach.cmake';attach.write_text(attachment(out,None,generated,runtime,local_services=local_services))
    sources=[Path(__file__),ROOT/'tools/firmware_module.py',ROOT/'tools/firmware_module_build.py',ROOT/'tools/title_providers.py',
             ROOT/'tools/native_memory_ownership.py',ROOT/'src/recompcore/memory_access.c',
             ROOT/'include/gcnllr/memory_access.h',ROOT/'include/gcnllr/firmware_module.h',
             ROOT/'include/gcnllr/recompcore_cpu.h',dependency/'Source/Core/Core/PowerPC/StaticRecomp/StaticRecompABI.h',attach]
    sources+=list((ROOT/'src/firmware_cpu').glob('*'))
    if local_services:sources+=[*__import__('title_providers').inputs(),ROOT/'include/gcnllr/firmware_services.h']
    sources+=list((runtime/'src/core').glob('cpu*.c'))+list((runtime/'src/core').glob('*.h'))
    sources+=list((runtime/'include/core').glob('*.h'))
    sources+=list((donor/'cmake/composite').glob('*.h'))
    sources+=[donor/'cmake/composite'/name for name in ('guest_cpu.c','gather_pipe.c')]
    sources+=[donor/'windows/compat/bw_getenv_cache.h']
    before={str(p):digest(p) for p in sorted(set(sources)) if p.is_file()}
    preparation=out/'preparation.json'
    write_json(preparation,{'inputs':before,'firmware':proof,'memory':memory,'local_services':local,
        'provider':'BIOS-only fixed native CPU, guarded physical24-MiB MEM1',
        'initialization':'none; owner starts actual reset/ROM sequence','donors':{'bluewake':pins['bluewake']['commit'],'recompcore':expected}})
    command=[cmake,'-S',ROOT/'src/firmware_cpu','-B',directory,'-G','Ninja',
             *cmake_compiler_args(cc=cc, ninja=ninja),'-DCMAKE_BUILD_TYPE=Release',
             '-DGCNLLR_RECOMPCORE='+str(dependency),'-DGCNLLR_FIRMWARE_ATTACHMENT='+str(attach),
             '-DGCNLLR_NATIVE_MEMORY_INCLUDE='+str(out/'memory/include')]
    command+=['-DGCNLLR_LOCAL_FIRMWARE_SERVICES='+('ON' if local_services else 'OFF')]
    if local_services:command+=['-DGCNLLR_FIRMWARE_PROVIDER_DIR='+str(__import__('title_providers').root()),'-DGCNLLR_LOCAL_SERVICES_DIR='+str(out/'local-services'),'-DGCNLLR_FIRMWARE_GENERATED='+str(generated)]
    # Clang's Windows driver links with lld-link; MinGW GCC uses its own linker.
    if env.get('OS')=='Windows_NT' and clang:command+=['-DCMAKE_SHARED_LINKER_FLAGS=-fuse-ld=lld']
    run(command,env=env,log=out/'configure.log')
    if local_services:
        run([cmake,'--build',directory,'--target','gcnllr_local_firmware_services','--parallel',str(jobs)],env=env,log=out/'local-services-build.log')
    run([cmake,'--build',directory,'--target','gGCNIPL_recomp','--parallel',str(jobs)],env=env,log=out/'build.log')
    if firmware_identity(firmware)!=parent:raise ValueError('Firmware source identity changed during build')
    for name,sha in {**before,**proof['inputs'],**proof['outputs']}.items():
        if digest(Path(name))!=sha:raise ValueError('BIOS module input changed: '+name)
    if local_services:
        for name,sha in {**local['inputs'],**local['outputs']}.items():
            if digest(Path(name))!=sha:raise ValueError('Local service input changed: '+name)
    candidates=[directory/('gcnllr-bios-cpu'+suffix) for suffix in ('.dll','.so','.dylib')]
    found=[p for p in candidates if p.is_file()]
    if len(found)!=1:raise ValueError('Missing/ambiguous native BIOS module')
    tools=configured_tools(directory,env,languages=('C',));binary=found[0]
    result=out/'built.json'
    write_json(result,{'module':str(binary),'sha256':digest(binary),'firmware':proof,
        'configuration':{'cpu_memory':'guarded','firmware_cpu':'module','firmware_blocks':blocks,'title_code':False,'physical_mem1_bytes':0x1800000,'native_gx_inline':native_gx_inline,'local_services':local_services,'native_calls':native_calls},
        'preparation':{'path':str(preparation),'sha256':digest(preparation)},'source_inputs':before,
        'tools':{str(p):digest(p) for p in tools},'qualification':'Normal source-built BIOS module; actual boot/control/cadence/audio unqualified'})
    return result


def main():
    p=argparse.ArgumentParser(description=__doc__)
    for name in ('work-root','firmware-native','out','build-directory'):p.add_argument('--'+name,type=Path,required=True)
    p.add_argument('--jobs',type=int,default=1)
    p.add_argument('--blocks',choices=('reference','prepared','lean','lean-memory','behaviour','behaviour-memory'),default='reference')
    p.add_argument('--native-gx-inline',action='store_true');p.add_argument('--local-services',action='store_true')
    p.add_argument('--title',type=Path,help='Optional title-owned firmware provider manifest')
    p.add_argument('--native-calls',action='store_true');a=p.parse_args()
    if a.title:
        from title_providers import configure
        configure(a.title)
    print(build(work_root(a.work_root),a.firmware_native,a.out,a.build_directory,a.jobs,a.blocks,a.native_gx_inline,a.local_services,a.native_calls))


if __name__=='__main__':main()
