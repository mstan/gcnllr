# SPDX-License-Identifier: MIT
"""Check native-object ABI, cross-directory rules and header dependencies."""
from __future__ import annotations
import argparse,json,os,subprocess
from pathlib import Path
from common import ROOT,digest,environment,run,write_json


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--out',type=Path,required=True)
    p.add_argument('--clang',type=Path,required=True)
    a=p.parse_args()
    if os.name!='nt':raise SystemExit('This optional fixture qualifies Windows MinGW64 objects')
    out=a.out.resolve()
    if out.exists():raise FileExistsError('Use a fresh fixture directory')
    out.mkdir(parents=True)
    source=out/'source';module=source/'module';machine=source/'machine'
    module.mkdir(parents=True);machine.mkdir()
    (source/'CMakeLists.txt').write_text('''cmake_minimum_required(VERSION 3.25)
project(NativeCompilerFixture C)
set(GCNLLR_FAST_TITLE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/module")
set(GCNLLR_FAST_TITLE_SOURCES "${GCNLLR_FAST_TITLE_DIR}/native.c")
add_subdirectory(machine)
if(GCNLLR_FAST_TITLE_CLANG)
 include("'''+(ROOT/'cmake/NativeTitleObjects.cmake').as_posix()+'''")
 gcnllr_native_title_objects()
else()
 target_sources(gcn_boot PRIVATE ${GCNLLR_FAST_TITLE_SOURCES})
 target_include_directories(gcn_boot PRIVATE "${GCNLLR_FAST_TITLE_DIR}")
endif()
''')
    (machine/'CMakeLists.txt').write_text('add_executable(gcn_boot main.c)\ntarget_compile_definitions(gcn_boot PRIVATE NATIVE_FIXTURE_TAG=8)\n')
    (machine/'main.c').write_text('#include <stdio.h>\nint native_value(void);\nint main(void){printf("%d\\n",native_value());return 0;}\n')
    (module/'native.c').write_text('#include "value.h"\nint native_value(void){return NATIVE_FIXTURE_VALUE+NATIVE_FIXTURE_TAG;}\n')
    header=module/'value.h';header.write_text('#define NATIVE_FIXTURE_VALUE 5\n')
    env=environment(out);cmake=Path('C:/msys64/mingw64/bin/cmake.exe')
    results={}
    for mode in ('parent','clang'):
        build=out/mode
        command=[cmake,'-S',source,'-B',build,'-G','Ninja',
            '-DCMAKE_C_COMPILER=C:/msys64/mingw64/bin/gcc.exe',
            '-DCMAKE_MAKE_PROGRAM=C:/msys64/mingw64/bin/ninja.exe',
            '-DCMAKE_BUILD_TYPE=Release']
        if mode=='clang':command += [f'-DGCNLLR_FAST_TITLE_CLANG={a.clang.resolve()}']
        run(command,env=env,log=out/f'{mode}-configure.log')
        run([cmake,'--build',build,'--parallel','1'],env=env,log=out/f'{mode}-initial.log')
        exe=build/'machine/gcn_boot.exe'
        initial=subprocess.check_output([exe],env=env,text=True).strip()
        if initial!='13':raise ValueError(mode+' ABI/compile definitions failed: '+initial)
        results[mode]={'initial':initial}
    # A no-op must leave the actual external object untouched. A subsequent
    # included-header edit must rebuild it and affect the linked executable.
    objects=list((out/'clang/native-title-clang').glob('*.obj'))
    if len(objects)!=1:raise ValueError('Expected one native external object')
    previous=objects[0].stat().st_mtime_ns
    run([cmake,'--build',out/'clang','--parallel','1'],env=env,log=out/'clang-noop.log')
    if objects[0].stat().st_mtime_ns!=previous:raise ValueError('No-op rebuilt the external object')
    header.write_text('#define NATIVE_FIXTURE_VALUE 7\n')
    for mode in results:
        run([cmake,'--build',out/mode,'--parallel','1'],env=env,log=out/f'{mode}-header.log')
        changed=subprocess.check_output([out/mode/'machine/gcn_boot.exe'],env=env,text=True).strip()
        if changed!='15':raise ValueError(mode+' missed the header dependency: '+changed)
        results[mode]['after_header_edit']=changed
    if objects[0].stat().st_mtime_ns==previous:raise ValueError('Changed header did not rebuild external object')
    write_json(out/'result.json',{'qualification':'compiler fixture only; not gameplay or performance acceptance',
        'clang_sha256':digest(a.clang),'cmake_adapter_sha256':digest(ROOT/'cmake/NativeTitleObjects.cmake'),
        'results':results,'no_op_rebuilt':False,'header_dependency_rebuilt':True})
    print(json.dumps(results),flush=True)


if __name__=='__main__':main()
