# SPDX-License-Identifier: MIT
"""Build our real-firmware machine against the complete pinned donor services."""
from __future__ import annotations
import argparse
import json
import re
from pathlib import Path
import shutil
import subprocess
from aurora_build import compiler_environment
from common import ROOT, digest, run, work_root, write_json
from native_services_build import copy_runtime
from native_memory_ownership import prepare as prepare_memory_ownership


def firmware_identity(generated: Path,receipt_name='firmware-native.json') -> dict:
    generated = generated.resolve()
    base = generated.parents[1]
    receipt = json.loads((base / receipt_name).read_text(encoding='utf-8'))
    outputs = receipt.get('outputs')
    if not isinstance(outputs, dict) or not outputs:
        raise ValueError('Firmware receipt has no source outputs')
    for name, expected in outputs.items():
        relative = Path(name)
        if relative.is_absolute() or '..' in relative.parts:
            raise ValueError('Firmware source escapes its generation')
        path = (base / relative).resolve()
        path.relative_to(base)
        if digest(path) != expected:
            raise ValueError('Firmware source differs from its receipt: ' + name)
    return receipt


def machine_sources() -> dict:
    files = list((ROOT/'src/recompcore').glob('*'))
    files += list((ROOT/'include/gcnllr').glob('recompcore*.h'))
    files += [ROOT/'include/gcnllr/native_card.h',ROOT/'include/gcnllr/memory_watch.h',
              ROOT/'include/gcnllr/memory_access.h',ROOT/'include/gcnllr/resident_memory.h']
    files += [ROOT/'include/gcnllr/native_firmware.h',ROOT/'include/gcnllr/native_module.h',ROOT/'include/gcnllr/native_rel.h',ROOT/'include/gcnllr/native_image.h',ROOT/'include/gcnllr/native_gx.h',ROOT/'include/gcnllr/display.h',ROOT/'include/gcnllr/native_audio_host.h']
    files += [ROOT/'include/gcnllr/native_rel_view.h',ROOT/'include/gcnllr/native_rel_module.inc']
    files += list((ROOT/'src/recompcore').glob('*/CMakeLists.txt'))
    files += [ROOT/'tools/recompcore_build.py',ROOT/'tools/native_services_build.py',ROOT/'tools/native_memory_ownership.py']
    files += list((ROOT/'src/native_services').glob('*.cpp'))
    files += list((ROOT/'src/native_services').glob('*.hpp'))
    files += list((ROOT/'src/native_services').glob('*.inc'))
    files += list((ROOT/'src/native_services').glob('*.cmake'))
    files += [ROOT/'src/native_services/CMakeLists.txt']
    files += list((ROOT/'src/software_gx').glob('*'))
    files += [ROOT/'include/gcnllr'/name for name in ('native_audio.h','native_ai.h','native_dsp.h')]
    # Bounded device-only source/header closure. The legacy DSP host/CPU
    # wrapper in dsp_lle/src is deliberately outside this machine provider.
    for directory in ('src/native_audio','src/native_dsp'):
        files += [p for p in (ROOT/directory).rglob('*') if p.is_file()]
    dsp_floor=ROOT/'third_party/lle/runtime/dsp_lle'
    files += list((dsp_floor/'Core/DSP').glob('*.cpp'))
    files += list((dsp_floor/'Core/DSP/Interpreter').glob('*.cpp'))
    files += [dsp_floor/'Core/DSP/Aot/Aot.cpp']
    for directory in ('Common','Core','fmt'):
        files += list((dsp_floor/directory).rglob('*.h'))
    files += [ROOT/'tools/dsp_aot.py',ROOT/'tools/prepare_dsp.py']
    files += [ROOT/'third_party/lle/runtime'/name for name in
              ('src/gx.c','src/gx_raster.c','include/gx/gx_raster.h')]
    for name in ('src/exi.c','src/rtc.c','src/memcard.c','src/mi.c','src/vi.c','src/cp.c','src/pe.c','src/si.c','include/si/si.h',
                 'include/exi/exi.h','include/exi/rtc.h','include/memcard/memcard.h',
                 'include/mi/mi.h','include/vi/vi.h','include/cp/cp.h','include/pe/pe.h','include/common/scalars.h'):
        files.append(ROOT/'third_party/lle/runtime'/name)
    return {str(p.relative_to(ROOT)).replace('\\','/'): digest(p)
            for p in sorted(files) if p.is_file()}


def configured_tools(directory: Path, env: dict) -> list[Path]:
    """Use CMake's resolved compilers, including caches storing bare names.

    The donor leaves clang/clang++ in CMakeCache even though Ninja uses an
    absolute compiler. Hashing those cache strings either fails or identifies
    a different PATH tool. CMake's compiler metadata records the actual path.
    """
    cache_path=directory/'CMakeCache.txt'
    cache={line.split(':',1)[0]:line.split('=',1)[1]
           for line in cache_path.read_text(encoding='utf-8').splitlines()
           if re.match(r'^[A-Z][A-Za-z0-9_]*:[^=]+=',line)}
    version=[]
    for part in ('MAJOR','MINOR','PATCH'):
        value=cache.get('CMAKE_CACHE_'+part+'_VERSION','')
        if not value.isdecimal():raise ValueError('Missing configured CMake version')
        version.append(value)
    metadata=directory/'CMakeFiles'/'.'.join(version)
    result=[cache_path]
    for language in ('C','CXX'):
        source=metadata/('CMake'+language+'Compiler.cmake')
        match=re.search(r'^set\(CMAKE_'+language+r'_COMPILER "([^"\r\n]+)"\)',
                        source.read_text(encoding='utf-8'),re.M)
        if not match or not Path(match[1]).is_absolute():
            raise ValueError('Missing resolved '+language+' compiler identity')
        compiler=Path(match[1]).resolve(strict=True)
        result.extend((source,compiler))
    make=cache.get('CMAKE_MAKE_PROGRAM','')
    resolved=str(Path(make)) if make and Path(make).is_absolute() else shutil.which(make,path=env['PATH']) if make else None
    if not resolved:raise ValueError('Missing configured build tool identity')
    result.append(Path(resolved).resolve(strict=True))
    return result


def dsp_catalog_identity(directory:Path,bios:Path,firmware:dict)->dict:
    """Verify original preparation evidence; never relabel current observations."""
    directory=directory.resolve();proof_path=directory.parent/'preparation.json'
    if directory.is_relative_to(ROOT):raise ValueError('DSP catalog must remain private')
    proof=json.loads(proof_path.read_text(encoding='utf-8'))
    original=proof['identity'];outputs=proof['outputs']
    if not isinstance(outputs,dict) or not outputs:raise ValueError('DSP preparation has no output identities')
    for name,expected in outputs.items():
        if not isinstance(name,str) or not re.fullmatch(r'[A-Za-z0-9_.-]+',name) or '..' in name:
            raise ValueError('DSP preparation output escapes its catalog')
        path=(directory/name).resolve()
        if path.parent!=directory or digest(path)!=expected:raise ValueError('DSP catalog differs from original preparation: '+name)
    manifest=json.loads((directory/'identity.json').read_text(encoding='utf-8'))
    sources=manifest['sources']
    if (not isinstance(sources,list) or len(sources)!=len(set(sources)) or sources[-1:]!=['catalog.cpp'] or
        any(not re.fullmatch(r'bodies_[0-9]{3}\.cpp',name) for name in sources[:-1]) or
        set(outputs)!={'bodies.h','identity.json','sources.cmake',*sources}):
        raise ValueError('Unexpected DSP catalog source/output shape')
    expected_cmake='set(GCNLLR_DSP_AOT_SOURCES\n'+''.join(f' "${{CMAKE_CURRENT_LIST_DIR}}/{name}"\n' for name in sources)+')\n'
    if (directory/'sources.cmake').read_text(encoding='utf-8')!=expected_cmake:
        raise ValueError('DSP catalog source list differs from its original identity')
    compiler=digest(ROOT/'tools/dsp_aot.py')
    if original['compiler']!=compiler or manifest['generator']!=compiler:
        raise ValueError('DSP catalog compiler differs from original preparation')
    floor=ROOT/'third_party/lle/runtime/dsp_lle'
    tables={name:digest(floor/name) for name in ('Core/DSP/DSPTables.cpp','Core/DSP/Interpreter/DSPIntTables.cpp')}
    normalize=lambda rows:{name.replace('\\','/'):sha for name,sha in rows.items()}
    if normalize(original['tables'])!=tables or normalize(manifest['isa_tables'])!=tables:
        raise ValueError('DSP ISA tables differ from original preparation')
    actual={name:digest(bios/name) for name in ('ipl.bin','dsp_rom.bin','dsp_coef.bin')}
    if actual!=original['firmware'] or actual['ipl.bin']!=firmware['identity']['ipl']:
        raise ValueError('DSP catalog firmware differs from the machine firmware inputs')
    captures=Path(proof['captures']).resolve();code_images=proof['code_images']
    if not code_images:raise ValueError('DSP preparation has no captured IRAM inputs')
    for name,sha in code_images.items():
        if Path(name).name!=name or (captures/name).resolve().parent!=captures or digest(captures/name)!=sha:
            raise ValueError('DSP captured input differs from original preparation')
    images=manifest['images']
    if (any(row['base'] not in (0,0x8000) or row['words']!=4096 for row in images) or
        [row['sha256'] for row in images if row['base']==0x8000]!=[actual['dsp_rom.bin']] or
        {row['sha256'] for row in images if row['base']==0}!=set(code_images.values())):
        raise ValueError('DSP catalog image identities differ from original inputs')
    return {'directory':str(directory),'preparation':{'path':str(proof_path),'sha256':digest(proof_path)},
            'original_preparation':proof,'catalog_identity':manifest,
            'qualification':'Original code discovery/preparation evidence; strict execution still requires a real run'}


def audio_inputs(dependency:Path,provider:str,bios:Path|None,catalog:Path|None,firmware:dict)->dict:
    if provider not in ('hle','aot','interpreter-development'):raise ValueError('Unknown DSP provider')
    if (provider=='aot')!=(catalog is not None):raise ValueError('AOT requires its prepared catalog; other engines cannot use one')
    result={'provider':provider,'strict':provider=='aot','development_only':provider=='interpreter-development'}
    if provider!='hle':
        if bios is None:raise ValueError('A floor DSP engine requires --bios with original ROM/coefficient inputs')
        bios=bios.resolve()
        if (bios/'dsp_rom.bin').stat().st_size!=8192 or (bios/'dsp_coef.bin').stat().st_size!=4096:
            raise ValueError('Invalid DSP ROM/coefficient size')
        hashes={name:digest(bios/name) for name in ('ipl.bin','dsp_rom.bin','dsp_coef.bin')}
        if hashes['ipl.bin']!=firmware['identity']['ipl']:raise ValueError('DSP BIOS differs from compiled machine firmware')
        result['firmware']={'directory':str(bios),'files':hashes}
    if catalog is not None:result['catalog']=dsp_catalog_identity(catalog,bios,firmware)
    # Current build observations are separate from the original catalog receipt.
    sources={str(ROOT/name):sha for name,sha in machine_sources().items() if
             name.startswith(('src/native_audio/','src/native_dsp/','third_party/lle/runtime/dsp_lle/')) or
             name in ('include/gcnllr/native_audio.h','include/gcnllr/native_ai.h','include/gcnllr/native_dsp.h','tools/dsp_aot.py','tools/prepare_dsp.py')}
    sources[str(dependency/'GXRuntime/src/audio_dma.c')]=digest(dependency/'GXRuntime/src/audio_dma.c')
    sources[str(dependency/'GXRuntime/src/aram.c')]=digest(dependency/'GXRuntime/src/aram.c')
    host=ROOT/'third_party/bluewake/runtime/host/src'
    sources[str(host/'audio_dma_stereo.h')]=digest(host/'audio_dma_stereo.h')
    if provider!='hle':
        sources.update({str(bios/name):sha for name,sha in result['firmware']['files'].items()})
    if catalog is not None:
        catalog=catalog.resolve();proof=result['catalog']['original_preparation']
        sources.update({str(catalog/name):sha for name,sha in proof['outputs'].items()})
        captures=Path(proof['captures']).resolve()
        sources.update({str(captures/name):sha for name,sha in proof['code_images'].items()})
        sources[str(catalog.parent/'preparation.json')]=result['catalog']['preparation']['sha256']
    if provider=='hle':
        for directory in (dependency/'Source/Core/Core/DSP',dependency/'Source/Core/Core/HW/DSPHLE'):
            for path in directory.rglob('*'):
                if path.is_file() and path.suffix in ('.h','.cpp'):sources[str(path)]=digest(path)
        for name in ('dsp_adapter.cpp','dsp_adapter_c.cpp','dsp_adapter_donor_stubs.cpp','dsp_hle_backend.cpp',
                     'dsp_adapter.h','dsp_adapter_c.h','dsp_hle_backend.h'):
            sources[str(host/name)]=digest(host/name)
        shim=ROOT/'third_party/bluewake/apple/ios/src/dsp_common_shim.cpp';sources[str(shim)]=digest(shim)
    result['current_rebuild_inputs']={'scope':'Conservative current audio device/engine source observations; not original generation provenance',
        'files':sources}
    return result


def scheduler_inputs(dependency:Path,selection:str)->dict:
    """Current host rebuild inputs; never original guest-generation provenance."""
    if selection not in ('immediate','lagged'):raise ValueError('Unknown scheduler provider')
    files=[ROOT/name for name in ('src/recompcore/scheduler.c','include/gcnllr/recompcore_scheduler.h',
        'src/recompcore/clock.c','include/gcnllr/recompcore_clock.h',
        'third_party/bluewake/runtime/host/src/cycle_domain.c','third_party/bluewake/runtime/host/src/cycle_domain.h')]
    files += [dependency/'GXRuntime/include/core/cpu.h',dependency/'GXRuntime/src/core/cpu_exception.c']
    return {'selection':selection,'identity':('hle-lagged-device-cursor-v1' if selection=='lagged' else 'immediate-device-advance-v1'),
        'build_selected':True,'current_rebuild_inputs':{'scope':'Current scheduler host inputs, not original guest-generation provenance',
            'files':{str(path):digest(path) for path in files}}}


def build(work: Path, generated: Path, jobs: int = 2,apploader:Path|None=None,cycle_cap:int=16384,sdk_hle:bool=True,title_math:bool=False,memory_watch:bool=False,fifo_worker:bool=True,gpu_visible_cache:bool=False,cooperative_vi:bool=False,resident_xfb:bool=False,graphics:str="aurora",dsp:str="hle",dsp_aot_dir:Path|None=None,bios:Path|None=None,scheduler:str="immediate",native_rel:str="checked") -> Path:
    if native_rel not in ('checked','observed'):raise ValueError('Unknown native REL provider')
    if native_rel=='observed' and memory_watch:raise ValueError('Observed REL and GPU write watch cannot each own MEM1')
    if scheduler not in ('immediate','lagged'):raise ValueError('Unknown scheduler provider')
    if graphics not in ('aurora','software'):raise ValueError('Unknown graphics provider')
    if graphics=='software':
        if resident_xfb:raise ValueError('Software GX uses eager copy materialization')
        fifo_worker=False;cooperative_vi=False
    if not 1<=cycle_cap<=65536:raise ValueError('CPU window must be 1..65536 cycles')
    if fifo_worker and memory_watch:raise ValueError('Concurrent FIFO translation requires content hashing; write-watch queries require stopped writers')
    if cooperative_vi and not fifo_worker:raise ValueError('Cooperating VI requires the FIFO translation worker')
    before = firmware_identity(generated)
    app_before=firmware_identity(apploader,'apploader-native.json') if apploader else None
    own_sources = machine_sources()
    donor = ROOT / 'third_party/bluewake'
    pins = json.loads((donor / 'config/dependencies.lock.json').read_text(encoding='utf-8'))
    dependency = work / 'dependencies/recompcore'
    audio=audio_inputs(dependency,dsp,bios,dsp_aot_dir,before)
    scheduler_before=scheduler_inputs(dependency,scheduler)
    memory=prepare_memory_ownership(dependency/'GXRuntime/include/core/cpu.h',
        donor/'cmake/composite',work/'recompcore-system/memory-ownership')
    expected = next(d['sha'] for d in pins['dependencies'] if d['id'] == 'recompcore')
    head = subprocess.check_output(['git','-C',dependency,'rev-parse','HEAD'],text=True).strip()
    if head != expected: raise ValueError('RecompCore differs from its donor lock')
    outer_lock = json.loads((ROOT / 'donors.lock.json').read_text(encoding='utf-8'))
    bluewake = subprocess.check_output(['git','-C',donor,'rev-parse','HEAD'],text=True).strip()
    if bluewake != outer_lock['bluewake']['commit']: raise ValueError('BlueWake differs from its pin')
    env = compiler_environment(work)
    cmake = shutil.which('cmake', path=env['PATH'])
    directory = work / 'native/app'
    logs = work / 'recompcore-system/logs'
    configure = [cmake,'-S',donor/'windows','-B',directory,'-G','Ninja',
        '-DBLUEWAKE_RECOMPCORE='+str(dependency),
        '-DGCNLLR_RECOMPCORE='+str(dependency),
        '-DGCNLLR_GRAPHICS_PROVIDER='+graphics,
        '-DGCNLLR_DSP_PROVIDER='+dsp,
        '-DGCNLLR_DSP_AOT_DIR='+(str(dsp_aot_dir.resolve()) if dsp_aot_dir else ''),
        '-DGCNLLR_DSP_BIOS_DIR='+(str(bios.resolve()) if bios else ''),
        '-DGCNLLR_NATIVE_MEMORY_INCLUDE='+str(work/'recompcore-system/memory-ownership/include'),
        '-DGCNLLR_RESIDENT_XFB='+('ON' if resident_xfb else 'OFF'),
        '-DFETCHCONTENT_BASE_DIR='+str(directory/'_deps'),
        '-DCMAKE_PROJECT_TOP_LEVEL_INCLUDES='+str(ROOT/'src/recompcore/attach.cmake'),
        '-DGCNLLR_FIRMWARE_NATIVE_DIR='+str(generated.resolve()),
        '-DGCNLLR_APPLOADER_NATIVE_DIR='+(str(apploader.resolve()) if apploader else ''),
        '-DGCNLLR_NATIVE_CYCLE_CAP='+str(cycle_cap),
        '-DGCNLLR_SCHEDULER_PROVIDER='+scheduler,
        '-DGCNLLR_REL_NATIVE_VIEW='+('ON' if native_rel=='observed' else 'OFF'),
        '-DGCNLLR_NATIVE_SDK='+('ON' if sdk_hle else 'OFF'),
        '-DGCNLLR_TITLE_MATH_HLE='+('ON' if title_math else 'OFF'),
        '-DGCNLLR_MEMORY_WATCH='+('ON' if memory_watch else 'OFF'),
        '-DGCNLLR_GX_FIFO_WORKER='+('ON' if fifo_worker else 'OFF'),
        '-DGCNLLR_GX_COOPERATIVE_VI='+('ON' if cooperative_vi else 'OFF'),
        '-DGCNLLR_GPU_VISIBLE_CACHE='+('ON' if gpu_visible_cache else 'OFF')]
    if not (directory/'CMakeCache.txt').is_file():
        configure += ['-DCMAKE_C_COMPILER=clang','-DCMAKE_CXX_COMPILER=clang++',
            '-DCMAKE_BUILD_TYPE=Release','-DCMAKE_C_FLAGS=-march=x86-64',
            '-DCMAKE_CXX_FLAGS=-march=x86-64','-DBUILD_TESTING=OFF',
            '-DCMAKE_EXE_LINKER_FLAGS=-fuse-ld=lld -Wl,/OPT:REF -Wl,/OPT:ICF',
            '-DCMAKE_SHARED_LINKER_FLAGS=-fuse-ld=lld']
    run(configure,env=env,log=logs/'configure-native-system.log')
    derived=[directory/'gcnllr-system/dsp_input_identity.h']
    if dsp=='hle':derived.append(directory/'gcnllr-dsp/adapted/ROM.cpp')
    derived.extend(configured_tools(directory,env))
    derived_audio={str(path):digest(path) for path in derived}
    run([cmake,'--build',directory,'--target','gcnllr-native-reset','--parallel',jobs],
        env=env,log=logs/'build-native-system.log')
    if firmware_identity(generated) != before:
        raise RuntimeError('Firmware identity changed during compilation')
    if apploader and firmware_identity(apploader,'apploader-native.json')!=app_before:
        raise RuntimeError('Apploader identity changed during compilation')
    if machine_sources() != own_sources:
        raise RuntimeError('Machine sources changed during compilation; rerun the build to verify the current candidate')
    if scheduler_inputs(dependency,scheduler)!=scheduler_before:
        raise RuntimeError('Scheduler source inputs changed during compilation')
    if audio_inputs(dependency,dsp,bios,dsp_aot_dir,before)!=audio or any(digest(Path(path))!=sha for path,sha in derived_audio.items()):
        raise RuntimeError('Audio engine/catalog/input identity changed during compilation')
    executable = directory/'gcnllr-system/gcnllr-native-reset.exe'
    if not executable.is_file(): raise FileNotFoundError(executable)
    runtime = copy_runtime(directory,executable.parent,graphics)
    write_json(work/'recompcore-system/native-build.json',{
        'executable':str(executable),'sha256':digest(executable),'firmware':before,
        'apploader':app_before,
        'runtime_libraries':runtime,
        'bluewake':bluewake,'recompcore':head,
        'machine_sources':own_sources,
        'memory_ownership':memory,
        'audio':audio,
        'audio_derived_inputs':{'files':derived_audio,'verified_after_build':True},
        'scheduler':scheduler_before,
        'configuration':{'graphics':graphics,'gpu_copies':'resident' if resident_xfb else 'eager',
            'scheduler':scheduler,'native_rel':native_rel,'dsp':dsp,'sdk':'hle' if sdk_hle else 'lle',
            'title_math':title_math,'memory_cache':'watch' if memory_watch else 'visible' if gpu_visible_cache else 'hash'},
        'native_cycle_cap':cycle_cap,'native_device_deadlines':True,'native_boot_chassis':True,'native_inline_boundary':True,
        'providers':{'cpu':'RecompCore native ABI6','clock':'BlueWake cycle_domain',
            'native_rel':'observed-native-v1' if native_rel=='observed' else 'checked-host',
            'firmware':'real ROM/EXI','audio':'common AI/ARAM/AID; DSP='+dsp,
            'graphics':('native GX/Aurora with device GP/CP/PE and VI scanout' if graphics=='aurora' else
                        'software-gx-abi8-serial-eager-v1 with sdl3-display2-owner-yuy2-v1 and machine CP/PE/VI'),
            'graphics_translation':'cooperating FIFO worker' if fifo_worker else 'synchronous FIFO',
            'graphics_synchronization':('synchronous software completion' if graphics=='software' else
                'nonblocking PE completion + completed scanout/recording ownership' if cooperative_vi else 'full observation barriers'),
            'xfb_memory':'immutable GPU generations with CPU/DMA observations' if resident_xfb else 'eager MEM1 materialization',
            'texture_copy_memory':('immutable GPU tile rows; exact I4/I8/RGB565/RGBA8 and Z16-to-IA8 views before RAM observation'
                if resident_xfb else 'eager MEM1 materialization'),
            'sdk':'native matrix/vector/J3D' if sdk_hle else 'original native guest bodies',
            'title_math':'optional title-native geometry/math' if title_math else 'original native guest bodies',
            'memory_generations':'host write-watch with actual-content fallback' if memory_watch else 'actual-content hashing'},
        'gpu_texture_generations':('software reads current MEM1' if graphics=='software' else
            'cache-flush/device-write publication' if gpu_visible_cache else 'actual-content hashing'),
        'qualification':'unverified native-system bring-up; no BIOS menu or performance claim'})
    return executable


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--work-root', required=True)
    parser.add_argument('--firmware-native', type=Path, required=True)
    parser.add_argument('--apploader-native', type=Path)
    parser.add_argument('--jobs', type=int, default=2)
    parser.add_argument('--cycle-cap',type=int,default=16384)
    parser.add_argument('--scheduler',choices=('immediate','lagged'),default='immediate',help='Build-time device scheduler; lagged is the unqualified HLE candidate')
    parser.add_argument('--native-rel',choices=('checked','observed'),default='checked',help='Build-time REL validation/dispatch provider; observed requires a compatible native module')
    parser.add_argument('--sdk',choices=('hle','lle'),default='hle')
    parser.add_argument('--title-math',action='store_true',help='Test the title module optional geometry/math provider')
    parser.add_argument('--memory-cache',choices=('watch','hash','visible'),default='hash')
    parser.add_argument('--gx-worker',choices=('threaded','synchronous'),default='threaded')
    parser.add_argument('--gx-sync',choices=('barrier','cooperative'),default='barrier')
    parser.add_argument('--gx-copies',choices=('eager','resident'),default='eager')
    parser.add_argument('--graphics',choices=('aurora','software'),default='aurora',help='Build-selected graphics provider; software selects its synchronous eager group')
    parser.add_argument('--dsp',choices=('hle','aot','interpreter-development'),default='hle')
    parser.add_argument('--dsp-aot-dir',type=Path,help='Private catalog with original parent preparation.json; required for AOT')
    parser.add_argument('--bios',type=Path,help='Original BIOS directory; required by floor DSP engines')
    args = parser.parse_args()
    if args.jobs < 1: parser.error('jobs must be positive')
    print(build(work_root(args.work_root), args.firmware_native, args.jobs,args.apploader_native,args.cycle_cap,args.sdk=='hle',args.title_math,args.memory_cache=='watch',args.gx_worker=='threaded',args.memory_cache=='visible',args.gx_sync=='cooperative',args.gx_copies=='resident',args.graphics,args.dsp,args.dsp_aot_dir,args.bios,args.scheduler,args.native_rel))


if __name__ == '__main__': main()
