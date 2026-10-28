# SPDX-License-Identifier: MIT
"""Exercise production per-source CPU options against real memory helpers."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools'))
from firmware_module_build import attachment
from native_memory_ownership import prepare
from aurora_build import compiler_environment


class FirmwareModuleBuild(unittest.TestCase):
    def test_sdk_provider_attaches_during_deferred_machine_configuration(self):
        work=Path('G:/Temp/Codex/gcnllr');runtime=work/'dependencies/recompcore/GXRuntime'
        cc=Path('C:/Program Files/Microsoft Visual Studio/2022/Community/VC/Tools/Llvm/x64/bin/clang.exe')
        cmake=Path('C:/Program Files/CMake/bin/cmake.exe')
        ninja=Path('C:/Program Files/Microsoft Visual Studio/2022/Community/Common7/IDE/CommonExtensions/Microsoft/CMake/Ninja/ninja.exe')
        if os.name!='nt' or not all(p.is_file() for p in (cc,cmake,ninja,runtime/'include/core/cpu.h')):
            self.skipTest('Pinned native CPU and Windows compiler fixture required')
        with tempfile.TemporaryDirectory(prefix='gcnllr-deferred-bios-sdk-') as temp:
            out=Path(temp);q=lambda p:str(p).replace('\\','/')
            prepare(runtime/'include/core/cpu.h',ROOT/'third_party/bluewake/cmake/composite',out/'memory')
            (out/'CMakeLists.txt').write_text(f'''cmake_minimum_required(VERSION 3.25)
project(DeferredBiosSdkContract C)
set(GCNLLR_ROOT "{q(ROOT)}")
set(GCNLLR_RECOMPCORE "{q(runtime.parent)}")
set(GCNLLR_PYTHON_EXECUTABLE "{q(sys.executable)}")
set(GCNLLR_FIRMWARE_SERVICES_BINARY_DIR "${{CMAKE_BINARY_DIR}}/owner-sdk")
add_library(gcnllr_recompcore_cpu INTERFACE)
target_include_directories(gcnllr_recompcore_cpu INTERFACE "{q(out/'memory/include')}" "{q(ROOT/'include')}" "{q(runtime/'include')}")
cmake_language(DEFER CALL include "{q(ROOT/'src/firmware_services/CMakeLists.txt')}")
''')
            build=out/'build';env=compiler_environment(work)
            for command in ([str(cmake),'-S',str(out),'-B',str(build),'-G','Ninja',
                             '-DCMAKE_C_COMPILER='+str(cc),'-DCMAKE_MAKE_PROGRAM='+str(ninja),'-DCMAKE_BUILD_TYPE=Release'],
                            [str(cmake),'--build',str(build),'--target','gcnllr_firmware_services','--parallel','1']):
                result=subprocess.run(command,env=env,capture_output=True,text=True,timeout=60)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)

    def test_firmware_uses_physical_mem1_and_native_helpers_use_cpu_limit(self):
        work=Path('G:/Temp/Codex/gcnllr');runtime=work/'dependencies/recompcore/GXRuntime'
        cc=Path('C:/Program Files/Microsoft Visual Studio/2022/Community/VC/Tools/Llvm/x64/bin/clang.exe')
        cmake=Path('C:/Program Files/CMake/bin/cmake.exe')
        ninja=Path('C:/Program Files/Microsoft Visual Studio/2022/Community/Common7/IDE/CommonExtensions/Microsoft/CMake/Ninja/ninja.exe')
        if os.name!='nt' or not all(p.is_file() for p in (cc,cmake,ninja,runtime/'include/core/cpu.h')):
            self.skipTest('Pinned native CPU and Windows compiler fixture required')
        with tempfile.TemporaryDirectory(prefix='gcnllr-firmware-options-') as temp:
            out=Path(temp);gen=out/'generated';(gen/'chunks').mkdir(parents=True)
            rels=out/'rels';rels.mkdir();(rels/'attach.cmake').write_text('')
            prepare(runtime/'include/core/cpu.h',ROOT/'third_party/bluewake/cmake/composite',out/'memory')
            (gen/'module-caller.h').write_text('/* caller-contract fixture */\n')
            (gen/'semantic-cpu_interpreter_float.c').write_text('int unused_native_float_contract(void){return 1;}\n')
            (gen/'semantic-cpu_interpreter_integer.c').write_text('''#ifdef BW_GUEST_MEM1
#error Native semantic helpers must use CPUState physical memory
#endif
#include "gcnllr/recompcore_cpu.h"
int native_semantic_contract(CPUState* cpu){
 return get_ram_ptr(cpu,0x817FFFFCu,4,0)==cpu->ram+0x17FFFFC &&
        !get_ram_ptr(cpu,0x81800000u,4,0);
}
''')
            (gen/'chunks/physical.c').write_text('''#include "gcnllr/recompcore_cpu.h"
_Static_assert(BW_GUEST_MEM1_SIZE==0x1800000u,"BIOS must use physical MEM1");
#ifdef BLUEWAKE_DIRECT_CALLS
#error BIOS must retain its own native owner boundary
#endif
int native_fixed_contract(CPUState* cpu){
 return get_ram_ptr(cpu,0x817FFFFCu,4,0)==cpu->ram+0x17FFFFC &&
        !get_ram_ptr(cpu,0x81800000u,4,0) && !get_ram_ptr(cpu,0x017FFFFEu,4,0);
}
''')
            (gen/'module-export.c').write_text('''#include "gcnllr/recompcore_cpu.h"
extern CPUState bw_guest_cpu;extern u8 bw_guest_mem1[];
int native_semantic_contract(CPUState*);int native_fixed_contract(CPUState*);
int main(void){bw_guest_cpu.ram=bw_guest_mem1;bw_guest_cpu.ram_size=0x1800000u;
 return !(native_semantic_contract(&bw_guest_cpu)&&native_fixed_contract(&bw_guest_cpu));}
''')
            (out/'storage.c').write_text('''#include "core/cpu.h"
CPUState bw_guest_cpu;u8 bw_guest_mem1[0x2000000u];
bool g_ppc_guest_aliases_overlap_mem1;
bool ppc_guest_alias_resolve(u32 a,u32 n,u8** p,u32* o){(void)a;(void)n;(void)p;(void)o;return false;}
''')
            (out/'attach.cmake').write_text(attachment(out,rels,gen,runtime))
            q=lambda p:str(p).replace('\\','/')
            (out/'CMakeLists.txt').write_text(f'''cmake_minimum_required(VERSION 3.25)
project(FirmwareMemoryContract C)
set(CMAKE_C_STANDARD 11)
set(GAME_ID GZLE01)
set(BLUEWAKE_FIXED_CPU ON)
set(BLUEWAKE_FIXED_MEM1 ON)
set(BLUEWAKE_GATHER_PIPE ON)
add_executable(gGZLE01_recomp storage.c)
target_include_directories(gGZLE01_recomp PRIVATE "{q(out/'memory/include')}" "{q(ROOT/'include')}" "{q(runtime/'include')}")
target_compile_definitions(gGZLE01_recomp PRIVATE BW_GUEST_MEM1=bw_guest_mem1 BW_GUEST_MEM1_SIZE=0x2000000u
 BLUEWAKE_DIRECT_CALLS=1 BLUEWAKE_EDGE_FILTER=1 DOLRECOMP_CPU_HEADER="core/cpu.h" GCNLLR_MEMORY_FIXED=1)
include("{q(out/'attach.cmake')}")
''')
            env=compiler_environment(work);build=out/'build'
            commands=[[str(cmake),'-S',str(out),'-B',str(build),'-G','Ninja',
                       '-DCMAKE_C_COMPILER='+str(cc),'-DCMAKE_MAKE_PROGRAM='+str(ninja),'-DCMAKE_BUILD_TYPE=Release'],
                      [str(cmake),'--build',str(build),'--parallel','1'],[str(build/'gGZLE01_recomp.exe')]]
            for command in commands:
                result=subprocess.run(command,env=env,capture_output=True,text=True,timeout=60)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)


if __name__=='__main__':unittest.main()
