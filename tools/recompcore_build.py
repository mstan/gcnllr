# SPDX-License-Identifier: MIT
"""Build our real-firmware machine against the complete pinned donor services."""
from __future__ import annotations
import argparse
import hashlib
import json
import os
import re
from pathlib import Path
import shutil
import subprocess
import sys
from aurora_build import compiler_environment
from object_cache import (cleared_arguments as cleared_object_cache_arguments, prepare as prepare_object_cache,
    resolve as resolve_object_cache, summary as object_cache_summary)
from common import ROOT, digest, run, work_root, write_json, GX_COPY_MODES, resolve_gx_copies
from native_services_build import copy_runtime
from native_memory_ownership import prepare as prepare_memory_ownership
from title_providers import inputs as provider_inputs,source as provider_source,root as provider_root


def firmware_identity(generated: Path,receipt_name='firmware-native.json',_seen=None) -> dict:
    generated = generated.resolve()
    base = generated.parents[1]
    seen=set() if _seen is None else set(_seen)
    if base in seen or len(seen)>=8:raise ValueError('Cyclic/overlong firmware source ancestry')
    seen.add(base)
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
    if receipt.get('caller_services'):
        services=receipt['caller_services'];parent=Path(services['parent_generated']).resolve()
        parent_base=parent.parents[1]
        if digest(parent_base/'firmware-native.json')!=services['policy']['parent_receipt_sha256']:
            raise ValueError('BIOS SDK parent receipt changed')
        original=firmware_identity(parent,receipt_name,seen)
        manifest_name=services['source_manifest']
        if manifest_name!='native/generated/chunk-sources.json' or manifest_name not in outputs:
            raise ValueError('Unknown firmware source manifest')
        rows=json.loads((base/manifest_name).read_text())['sources']
        expected={name:sha for name,sha in original['outputs'].items()
                  if Path(name).parent.as_posix()=='native/generated/chunks' and name.endswith('.c')}
        if len(rows)!=len(expected) or {r['name'] for r in rows}!=set(expected):
            raise ValueError('Incomplete/duplicate BIOS SDK source manifest')
        for row in rows:
            name=row['name'];path=Path(row['path']).resolve()
            wanted=(base/name).resolve() if name in outputs else (parent_base/name).resolve()
            sha=outputs[name] if name in outputs else expected[name]
            if path!=wanted or row['sha256']!=sha or digest(path)!=sha:
                raise ValueError('BIOS SDK chunk source changed: '+name)
        if Path(services['header_directory']).resolve()!=parent:
            raise ValueError('BIOS SDK header directory differs from verified parent')
    return receipt


def _machine_core() -> Path:
    return Path(os.environ.get('GCNLLR_CORE_SOURCE_DIR',ROOT/'third_party/lle/runtime')).resolve()


def machine_sources() -> dict:
    canonical_core=ROOT/'third_party/lle/runtime'
    actual_core=_machine_core()
    files = list((ROOT/'src/recompcore').glob('*'))
    files += list((ROOT/'third_party/droid-gc').glob('font_*.bin'))
    files += list((ROOT/'include/gcnllr').glob('recompcore*.h'))
    files += [ROOT/'include/gcnllr/native_card.h',ROOT/'include/gcnllr/memory_watch.h',
              ROOT/'include/gcnllr/memory_access.h',ROOT/'include/gcnllr/resident_memory.h',ROOT/'include/gcnllr/gx_fifo_owner.h']
    files += [ROOT/'include/gcnllr/native_firmware.h',ROOT/'include/gcnllr/native_module.h',ROOT/'include/gcnllr/native_rel.h',ROOT/'include/gcnllr/native_image.h',ROOT/'include/gcnllr/native_gx.h',ROOT/'include/gcnllr/display.h',ROOT/'include/gcnllr/native_audio_host.h']
    files += [ROOT/'include/gcnllr/native_rel_view.h',ROOT/'include/gcnllr/native_rel_module.inc']
    files += [ROOT/'include/gcnllr/device_domains.h']
    files += [ROOT/'third_party/lle/runtime/include/gcnllr/native_share.h',
              ROOT/'third_party/lle/runtime/include/gc_wii/dsp_clock.h',
              ROOT/'third_party/lle/runtime/include/gc_wii/ppc_clock.h',
              ROOT/'third_party/lle/runtime/include/gc_wii/reservation.h',
              ROOT/'third_party/lle/runtime/include/gc_wii/fifo_reader.h']
    files += [ROOT/'third_party/lle/runtime/src'/name for name in ('device_domains.c','resident_memory.c')]
    files += list((ROOT/'src/recompcore').glob('*/CMakeLists.txt'))
    files += [ROOT/'tools/recompcore_build.py',ROOT/'tools/native_services_build.py',ROOT/'tools/native_memory_ownership.py',ROOT/'tools/firmware_blocks.py']
    files += [ROOT/'cmake/RecompNet.cmake', ROOT/'cmake/GbaLink.cmake', ROOT/'src/gba/link.inc']
    # Pinned shared host cores compiled into the native host and native GX.
    files += [ROOT/'cmake/SharedHostCores.cmake', ROOT/'cmake/SharedHostServices.cmake']
    for core in ('recomp-input-core','recomp-presentation-core'):
        base=ROOT/'external/shared-cores'/core
        files += [base/'CMakeLists.txt']
        files += [p for p in (base/'include').rglob('*') if p.is_file()]
        files += [p for p in (base/'src').rglob('*') if p.is_file()]
    # Native output moved under the explicit optional Audio provider. Retain
    # its real source identity in the existing current-build manifest.
    audio=ROOT/'external/shared-cores/recomp-audio-core'
    files += [audio/name for name in (
        'CMakeLists.txt','include/recomp_audio_aurora.h',
        'include/recomp_audio_aurora_private.hpp','include/recomp_audio_pcm_batch.hpp',
        'backends/aurora/provider.cmake','backends/aurora/adapt.cmake',
        'backends/aurora/session.cpp')]
    files += [ROOT/'include/gcnllr/firmware_services.h',ROOT/'tools/aurora_retail.py',ROOT/'tools/title_providers.py']
    files += provider_inputs()
    files += [ROOT/'tools/firmware_module.py',ROOT/'include/gcnllr/firmware_module.h']
    files += [ROOT/'tools/firmware_module_build.py']
    files += [ROOT/'tools/firmware_cpu_build.py']
    files += [ROOT/'third_party/lle/runtime'/name for name in ('include/gcnllr/native_fiber.h','src/native_fiber.cpp')]
    files += list((ROOT/'src/firmware_cpu').glob('*'))
    files += list((ROOT/'src/firmware_services').glob('*'))
    files += list((ROOT/'src/native_services').glob('*.cpp'))
    files += list((ROOT/'src/native_services').glob('*.hpp'))
    files += list((ROOT/'src/native_services').glob('*.inc'))
    files += list((ROOT/'src/native_services').glob('*.cmake'))
    files += [ROOT/'src/native_services/CMakeLists.txt']
    # Enumerate the configured provider itself. A different gitlink may
    # omit new headers (or have none when building from a linked tree).
    for directory,pattern in (('native/gx','*'),('include/gcnllr','*.h'),
                              ('include/gc_wii/execution','*'),
                              ('dsp_lle/native','**/*'),('dsp_lle/include/gcnllr','*.h')):
        files += [p for p in (actual_core/directory).glob(pattern) if p.is_file()]
    files += list((ROOT/'src/software_gx').glob('*'))
    files += [ROOT/'include/gcnllr'/name for name in ('native_audio.h','native_ai.h','native_dsp.h')]
    # Bounded device-only source/header closure. The legacy DSP host/CPU
    # wrapper in dsp_lle/src is deliberately outside this machine provider.
    for directory in ('src/native_audio','src/native_dsp'):
        files += [p for p in (ROOT/directory).rglob('*') if p.is_file()]
    dsp_floor=actual_core/'dsp_lle'
    files += list((dsp_floor/'Core/DSP').glob('*.cpp'))
    files += list((dsp_floor/'Core/DSP/Interpreter').glob('*.cpp'))
    files += [dsp_floor/'Core/DSP/Aot/Aot.cpp']
    for directory in ('Common','Core','fmt'):
        files += list((dsp_floor/directory).rglob('*.h'))
    files += [ROOT/'tools/dsp_aot.py',ROOT/'tools/dsp_prepare.py']
    files += [ROOT/'third_party/lle/runtime'/name for name in
              ('src/gx.c','src/gx_raster.c','include/gx/gx_raster.h')]
    for name in ('src/exi.c','src/rtc.c','src/memcard.c','src/mi.c','src/vi.c','src/cp.c','src/pe.c','src/si.c','include/si/si.h',
                 'include/exi/exi.h','include/exi/rtc.h','include/memcard/memcard.h',
                 'include/mi/mi.h','include/vi/vi.h','include/cp/cp.h','include/pe/pe.h','include/common/scalars.h'):
        files.append(ROOT/'third_party/lle/runtime'/name)
    # Keep canonical receipt labels, but hash the actual selected provider.
    result={}
    for path in files:
        actual=actual_core/path.relative_to(canonical_core) if path.is_relative_to(canonical_core) else path
        if not actual.is_file():continue
        if actual.is_relative_to(actual_core):
            label='third_party/lle/runtime/'+actual.relative_to(actual_core).as_posix()
        elif path.is_relative_to(ROOT):
            label=path.relative_to(ROOT).as_posix()
        else:
            label='title-providers/'+path.relative_to(provider_root()).as_posix()
        result[label]=digest(actual)
    return result


def configured_tools(directory: Path, env: dict,languages=('C','CXX')) -> list[Path]:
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
    for language in languages:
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
    floor=_machine_core()/'dsp_lle'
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
    result={'provider':provider,'strict':False,'development_only':provider=='interpreter-development'}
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
    runtime=_machine_core()
    runtime_prefix='third_party/lle/runtime/'
    sources={str(runtime/name.removeprefix(runtime_prefix) if name.startswith(runtime_prefix) else ROOT/name):sha
             for name,sha in machine_sources().items() if
             name=='third_party/lle/runtime/include/gc_wii/dsp_clock.h' or
             name.startswith(('src/native_audio/','src/native_dsp/','third_party/lle/runtime/dsp_lle/')) or
             name in ('include/gcnllr/native_audio.h','include/gcnllr/native_ai.h','include/gcnllr/native_dsp.h','tools/dsp_aot.py','tools/dsp_prepare.py')}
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


def scheduler_inputs(dependency:Path,selection:str,service_stack:str='coupled',firmware_services:str='original')->dict:
    """Current host rebuild inputs; never original guest-generation provenance."""
    if selection not in ('immediate','lagged'):raise ValueError('Unknown scheduler provider')
    files=[ROOT/name for name in ('src/recompcore/scheduler.c','include/gcnllr/recompcore_scheduler.h',
        'src/recompcore/clock.c','include/gcnllr/recompcore_clock.h',
        'third_party/bluewake/runtime/host/src/cycle_domain.c','third_party/bluewake/runtime/host/src/cycle_domain.h')]
    files += [_machine_core()/'include/gc_wii/ppc_clock.h',
              dependency/'GXRuntime/include/core/cpu.h',dependency/'GXRuntime/src/core/cpu_exception.c']
    if service_stack in ('independent','native-video','native-memory'):
        runtime=_machine_core()
        files += [runtime/'src/device_domains.c',runtime/'include/gcnllr/device_domains.h',ROOT/'include/gcnllr/recompcore_video_read.h']
    elif service_stack!='coupled':raise ValueError('Unknown cooperating service stack')
    if service_stack=='native-memory':
        files.append(ROOT/'src/recompcore/guest_memory_dirty.c')
        # The title-owned SDK bridge publishes dirty memory only when those
        # firmware services are compiled; otherwise it is not a build input.
        if firmware_services!='original':files.append(provider_source('src/firmware_services/bridge.c'))
    return {'selection':selection,'service_stack':service_stack,'identity':('owner-published-native-memory-v1' if service_stack=='native-memory' else 'native-video-register-view-v1' if service_stack=='native-video' else 'bluewake-independent-device-domains-v1' if service_stack=='independent' else
            'hle-lagged-device-cursor-v1' if selection=='lagged' else 'immediate-device-advance-v1'),
        'build_selected':True,'current_rebuild_inputs':{'scope':'Current scheduler host inputs, not original guest-generation provenance',
            'files':{str(path):digest(path) for path in files}}}


def function_source_identity(directory: Path, manifest: Path) -> dict:
    index = directory / 'gcnllr-system/function_sources.list'
    sources = [Path(path) for path in index.read_text(encoding='utf-8').splitlines() if path]
    if not sources:
        raise ValueError('Configured function-native source list is empty')
    backend = Path(os.environ.get('GCNLLR_POWERPC_SOURCE_DIR',ROOT/'third_party/lle/recompiler'))/'src/backend'
    inputs = [manifest, index, backend / 'native_function_abi.h', backend / 'native_function_fp.h', *sources]
    hashes = hashlib.sha256()
    for path in inputs:
        hashes.update(bytes.fromhex(digest(path)))
    return {'manifest':str(manifest),'sha256':hashes.hexdigest(),'compiled_sources':len(sources)}


def renderer_recipe_contract(*, graphics='aurora', render_pipeline='auto', game_state=False,
                             gpu_frame_packets=None, core_source=None, function_native=False, gx_copies="auto", direct_display_copy=False, **_unused) -> dict | None:
    """Resolve host defaults, then use the renderer-owned ABI selector."""
    if graphics != 'aurora':
        return None
    if render_pipeline == 'auto':
        render_pipeline = 'packet' if game_state else 'retail'
    if gpu_frame_packets is None:
        gpu_frame_packets=bool(function_native and render_pipeline=='retail' and copy_ownership(
            graphics,gx_copies,direct_display_copy=direct_display_copy,game_state=game_state)['gpu_owned_textures'])
    from pipeline_cache import selected_runtime_recipe_abi
    return selected_runtime_recipe_abi(render_pipeline, gpu_frame_packets, core_source=core_source)


def copy_ownership(graphics='aurora', gx_copies='auto', *, direct_display_copy=False, game_state=False) -> dict:
    """Resolve --gx-copies once and spell it as the build's provider switches."""
    mode,source=resolve_gx_copies(graphics,gx_copies,direct_display_copy=direct_display_copy,game_state=game_state)
    if game_state and mode!='eager':
        raise ValueError('Game checkpoints require eager copies; --gx-copies %s retains GPU-owned or resident copies'%mode)
    return {'mode':mode,'source':source,
            'resident_xfb':mode in ('resident','streamed','composed'),
            'streamed_copies':mode in ('streamed','composed'),
            'composed_scanout':mode=='composed',
            'gpu_owned_display':mode in ('gpu-owned-display','gpu-owned'),
            'gpu_owned_textures':mode=='gpu-owned'}


def build(work: Path, generated: Path|None, jobs: int = 2,apploader:Path|None=None,cycle_cap:int=16384,sdk_hle:bool=True,title_math:bool=False,memory_watch:bool=False,fifo_worker:bool=True,gpu_visible_cache:bool=False,cooperative_vi:bool=False,graphics:str="aurora",dsp:str="hle",dsp_aot_dir:Path|None=None,bios:Path|None=None,scheduler:str="immediate",native_rel:str="checked",service_stack:str|None=None,firmware_blocks:str="reference",firmware_services:str="original",firmware_cpu:str="reference",copy_owner:str="auto",gx_submission:str="segmented",firmware_access:str="checked",gx_completion:str="physical",native_pipeline:bool=False,firmware_gx_group:str="entries",firmware_timing:str="strict",render_pipeline:str="auto",vertex_preparation:str="planned",firmware_sampler:str="reference",compiled_surfaces:bool=False,*,resource_epochs:bool|None=None,direct_display_copy:bool=False,function_native_sources:Path|None=None,gx_copies:str='auto',protected_xfb_memory:bool=False,gpu_frame_packets:bool|None=None,gx_one_copy:bool|None=None,persistent_geometry:bool|None=None,function_stack_spans:bool|None=None,gba_link=None,netplay:bool=False,recomp_net_root:Path|None=None,native_thp_video:bool=False,game_state:bool=False,build_type:str='Release',development:bool=False,object_cache:Path|None=None,object_cache_size:str|None=None) -> Path:
    if build_type not in ('Release','Debug'):raise ValueError('Choose the engine quick or release build')
    # Opt-in shared compiled-object cache; GCNLLR_OBJECT_CACHE when not given.
    shared_objects=resolve_object_cache(object_cache,object_cache_size)
    function_manifest = function_native_sources.resolve(strict=True) if function_native_sources else None
    if netplay and (not (function_manifest or game_state) or graphics!='aurora'):
        raise ValueError('Netplay requires a native title or checkpoint build with Aurora graphics')
    # One copy-ownership resolution for every caller (common.resolve_gx_copies):
    # auto is GPU-owned display and texture copies wherever the rest of this
    # selection allows them. Explicit choices are validated below, never replaced.
    copies=copy_ownership(graphics,gx_copies,direct_display_copy=direct_display_copy,game_state=game_state)
    gx_copies,gx_copies_source=copies['mode'],copies['source']
    resident_xfb,streamed_copies,composed_scanout=copies['resident_xfb'],copies['streamed_copies'],copies['composed_scanout']
    gpu_owned_display,gpu_owned_textures=copies['gpu_owned_display'],copies['gpu_owned_textures']
    net_root = recomp_net_root.resolve(strict=True) if recomp_net_root else None
    # One RAM admission per generated stack span is a pure engine optimization:
    # every span falls back to the checked access path when admission fails.
    if function_stack_spans is None:function_stack_spans=function_manifest is not None
    if function_stack_spans and not function_manifest:
        raise ValueError('Function stack spans require a function-native source manifest')
    if firmware_sampler not in ('reference','native'):raise ValueError('Unknown firmware sampler')
    if firmware_sampler=='native' and firmware_services not in ('native-gx','native-gx-inline'):
        raise ValueError('Native sampler requires the verified native GX caller provider')
    if vertex_preparation not in ('planned','reference'):raise ValueError('Unknown vertex preparation')
    if render_pipeline=='auto':render_pipeline='retail' if graphics=='aurora' and not game_state else 'packet'
    # A single synchronous owner retains copies until a real observer.
    # Keep explicit provider selections and their compatibility checks.
    native_retail=bool(function_manifest and render_pipeline=='retail' and gpu_owned_textures)
    if gpu_frame_packets is None:gpu_frame_packets=native_retail
    if gx_one_copy is None:gx_one_copy=native_retail and gpu_frame_packets and not protected_xfb_memory
    if service_stack is None:service_stack='native-memory' if native_retail else 'coupled'
    if gx_one_copy and (not gpu_frame_packets or protected_xfb_memory or render_pipeline!='retail'):
        raise ValueError('One-copy GX requires guarded memory and a single native frame owner')
    if gpu_frame_packets and not gpu_owned_textures:
        raise ValueError('Single frame packets require GPU ownership of display and texture copies')
    if gpu_owned_display:
        if graphics!='aurora' or direct_display_copy or streamed_copies or composed_scanout:
            raise ValueError('GPU-owned display requires the Aurora display-only ownership provider')
        resident_xfb=True;cooperative_vi=True;fifo_worker=False;gx_submission='queued'
    if protected_xfb_memory and (not gpu_owned_display or os.name!='nt' or memory_watch or native_rel!='checked'):
        raise ValueError('Protected XFB memory requires a Windows GPU-owned display with no competing memory observer')
    if compiled_surfaces and render_pipeline!='retail':raise ValueError('Prepared surfaces require the Aurora retail renderer')
    if direct_display_copy and (graphics!='aurora' or resident_xfb or gx_submission!='segmented'):
        raise ValueError('Direct display copies require eager Aurora graphics')
    if render_pipeline=='retail' or game_state:fifo_worker=False
    else:vertex_preparation='reference'
    if render_pipeline not in ('packet','retail'):raise ValueError('Unknown render pipeline')
    if render_pipeline=='retail' and graphics!='aurora':raise ValueError('Native retail pipeline requires Aurora')
    if firmware_timing not in ('strict','bounded'):raise ValueError('Unknown firmware timing provider')
    if firmware_timing=='bounded' and firmware_services not in ('sdk','native-gx','native-gx-inline'):raise ValueError('Bounded operation timing requires the host native caller provider')
    if firmware_gx_group not in ('entries','closures'):raise ValueError('Unknown native GX call-group provider')
    if firmware_gx_group=='closures' and firmware_services not in ('native-gx','native-gx-inline'):raise ValueError('Native call groups require a host native GX provider')
    if service_stack not in ('coupled','independent','native-video','native-memory'):raise ValueError('Unknown cooperating service stack')
    if gx_completion not in ('physical','owned'):raise ValueError('Unknown graphics completion provider')
    if gx_completion=='owned' and not composed_scanout:raise ValueError('Owned completion requires composed graphics')
    if gx_submission not in ('segmented','batched','queued'):raise ValueError('Unknown graphics submission provider')
    if gx_submission!='segmented' and not (composed_scanout or gpu_owned_display):raise ValueError('Batched/queued submission requires GPU ownership')
    if firmware_access not in ('checked','spans'):raise ValueError('Unknown firmware access provider')
    if firmware_access=='spans' and firmware_services not in ('sdk','native-gx','native-gx-inline','module-native'):raise ValueError('Firmware spans require native SDK services')
    if copy_owner not in ('auto','whole','sliced'):raise ValueError('Unknown copy ownership provider')
    if copy_owner=='auto':copy_owner='sliced' if composed_scanout or gpu_owned_display else 'whole'
    if copy_owner=='sliced' and not (composed_scanout or gpu_owned_display):raise ValueError('Sliced ownership requires GPU-owned display')
    if composed_scanout:
        streamed_copies=True;fifo_worker=False
    if service_stack=='native-memory' and fifo_worker:raise ValueError('Native memory publisher requires machine-thread FIFO translation')
    if native_pipeline and fifo_worker:raise ValueError('Native memory/FIFO ingress requires machine-thread translation')
    if streamed_copies:
        if graphics!='aurora':raise ValueError('Streamed copies require Aurora')
        resident_xfb=True;cooperative_vi=True
    if native_rel not in ('checked','observed'):raise ValueError('Unknown native REL provider')
    if native_rel=='observed' and memory_watch:raise ValueError('Observed REL and GPU write watch cannot each own MEM1')
    if scheduler not in ('immediate','lagged'):raise ValueError('Unknown scheduler provider')
    if graphics not in ('aurora','software'):raise ValueError('Unknown graphics provider')
    if graphics=='software':
        if resident_xfb:raise ValueError('Software GX uses eager copy materialization')
        fifo_worker=False;cooperative_vi=False
    if not 1<=cycle_cap<=65536:raise ValueError('CPU window must be 1..65536 cycles')
    if fifo_worker and memory_watch:raise ValueError('Concurrent FIFO translation requires content hashing; write-watch queries require stopped writers')
    can_track=bool(function_manifest and sdk_hle and resident_xfb and render_pipeline=='retail'
                   and not (fifo_worker or memory_watch or gpu_visible_cache or protected_xfb_memory))
    if resource_epochs is None:resource_epochs=native_retail and can_track
    if persistent_geometry is None:persistent_geometry=native_retail and (gpu_visible_cache or resource_epochs)
    if persistent_geometry:
        if render_pipeline!='retail' or not (gpu_visible_cache or resource_epochs):
            raise ValueError('Persistent geometry requires retail Aurora and observed memory epochs')
        compiled_surfaces=True
    if resource_epochs and not can_track:
        raise ValueError('Resource tracking requires synchronous retail HLE and checked MEM1 writes')
    if cooperative_vi and not fifo_worker and not (streamed_copies or resident_xfb):raise ValueError('Cooperating VI requires threaded translation or an observed owner-copy group')
    if firmware_blocks not in ('reference','prepared','lean','lean-memory','behaviour','behaviour-memory'):raise ValueError('Unknown firmware native-block provider')
    if firmware_services not in ('original','sdk','native-gx','native-gx-inline','module-native'):raise ValueError('Unknown firmware caller-service provider')
    if firmware_services in ('native-gx','native-gx-inline') and firmware_cpu!='module':raise ValueError('Native GX services require the native CPU module')
    if firmware_services=='module-native' and firmware_cpu!='module':raise ValueError('Local firmware services require the native CPU module')
    if firmware_cpu not in ('reference','module'):raise ValueError('Unknown firmware CPU provider')
    if firmware_blocks in ('lean','lean-memory','behaviour','behaviour-memory') and firmware_cpu!='module':raise ValueError('Lean blocks require the native CPU module')
    hle_boot=generated is None
    if hle_boot and (not apploader or firmware_cpu!='reference' or firmware_services!='original' or
                     firmware_blocks!='reference' or dsp!='hle' or firmware_timing!='strict' or
                     firmware_access!='checked' or firmware_sampler!='reference'):
        raise ValueError('HLE boot needs a disc apploader, HLE DSP and no IPL-specific providers')
    before = {'identity':{'ipl':None}} if hle_boot else firmware_identity(generated)
    if before.get('caller_services') or before.get('identity',{}).get('block_preparation'):
        raise ValueError('Pass the original firmware generation; build selections prepare derived sources')
    native_gx_before=None;native_gx_dir=None
    if firmware_services in ('native-gx','native-gx-inline'):
        from firmware_native_gx import prepare as prepare_gx
        donor_sources=ROOT/'third_party/bluewake'
        keys=[provider_source('hooks/firmware_native_gx.py'),ROOT/'tools/firmware_module.py',ROOT/'tools/firmware_blocks.py',
              generated.parents[1]/'firmware-native.json']
        keys += [donor_sources/'scripts/windows'/name for name in ('native_gx_gen.py','fast_blocks.py','lean_memory.py')]
        keys += [donor_sources/'cmake/composite'/name for name in ('native_gx_run.h','native_replay.h','inline_fp.h')]
        if firmware_services=='native-gx-inline':
            from firmware_gx_staged import prepare as prepare_gx
            keys += [provider_source('hooks/firmware_gx_staged.py'),provider_source('src/firmware_services/native_gx_staged.h')]
        key=hashlib.sha256((firmware_gx_group+''.join(digest(p) for p in keys)).encode()).hexdigest()[:16]
        native_gx_dir=work/'recompcore-system'/('native-gx-'+key)
        native_gx_before=prepare_gx(generated,native_gx_dir,closures=firmware_gx_group=='closures')
    if firmware_blocks=='prepared':
        from firmware_blocks import prepare
        generated=prepare(work,generated,before)
        before=firmware_identity(generated)
    if firmware_services in ('sdk','native-gx','native-gx-inline','module-native'):
        from firmware_services import prepare_firmware
        generated=prepare_firmware(work,generated,before)
        before=firmware_identity(generated)
    if bool(before.get('caller_services'))!=(firmware_services in ('sdk','native-gx','native-gx-inline','module-native')):
        raise ValueError('Firmware caller-service input differs from build selection')
    app_before=firmware_identity(apploader,'apploader-native.json') if apploader else None
    own_sources = machine_sources()
    core_source = _machine_core()
    renderer_recipe_abi = None
    if graphics == 'aurora':
        from pipeline_cache import configured_recipe_abi,known_recipe_variants
        recipe_selection = renderer_recipe_contract(render_pipeline=render_pipeline,
            gpu_frame_packets=gpu_frame_packets, core_source=core_source)
    donor = ROOT / 'third_party/bluewake'
    from workflow_support import prepare_dependency
    dependency = prepare_dependency(ROOT, work, 'recompcore')
    audio=audio_inputs(dependency,dsp,bios,dsp_aot_dir,before)
    scheduler_before=scheduler_inputs(dependency,scheduler,service_stack,firmware_services)
    memory=prepare_memory_ownership(dependency/'GXRuntime/include/core/cpu.h',
        donor/'cmake/composite',work/'recompcore-system/memory-ownership')
    head = subprocess.check_output(['git','-C',dependency,'rev-parse','HEAD'],text=True).strip()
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
        '-DGCNLLR_CORE_SOURCE_DIR='+str(core_source),
        '-DGCNLLR_POWERPC_SOURCE_DIR='+os.environ.get('GCNLLR_POWERPC_SOURCE_DIR',str(ROOT/'third_party/lle/recompiler')),
        '-DGCNLLR_GRAPHICS_PROVIDER='+graphics,
        '-DGCNLLR_RENDER_PIPELINE='+render_pipeline,
        '-DGCNLLR_VERTEX_PREPARATION='+vertex_preparation,
        '-DGCNLLR_COMPILED_SURFACES='+('ON' if compiled_surfaces else 'OFF'),
        '-DGCNLLR_PERSISTENT_GEOMETRY='+('ON' if persistent_geometry else 'OFF'),
        '-DGCNLLR_DIRECT_DISPLAY_COPY='+('ON' if direct_display_copy else 'OFF'),
        '-DGCNLLR_GPU_OWNED_DISPLAY='+('ON' if gpu_owned_display else 'OFF'),
        '-DGCNLLR_GPU_OWNED_TEXTURES='+('ON' if gpu_owned_textures else 'OFF'),
        '-DGCNLLR_GPU_FRAME_PACKETS='+('ON' if gpu_frame_packets else 'OFF'),
        '-DGCNLLR_GX_ONE_COPY='+('ON' if gx_one_copy else 'OFF'),
        '-DGCNLLR_PROTECTED_XFB_MEMORY='+('ON' if protected_xfb_memory else 'OFF'),
        '-DGCNLLR_DSP_PROVIDER='+dsp,
        '-DGCNLLR_DSP_AOT_DIR='+(str(dsp_aot_dir.resolve()) if dsp_aot_dir else ''),
        '-DGCNLLR_DSP_BIOS_DIR='+(str(bios.resolve()) if bios else ''),
        '-DGCNLLR_NATIVE_MEMORY_INCLUDE='+str(work/'recompcore-system/memory-ownership/include'),
        '-DGCNLLR_RESIDENT_XFB='+('ON' if resident_xfb else 'OFF'),
        '-DFETCHCONTENT_BASE_DIR='+str(directory/'_deps'),
        '-DCMAKE_PROJECT_TOP_LEVEL_INCLUDES='+str(ROOT/'src/recompcore/attach.cmake'),
        '-DGCNLLR_HLE_BOOT='+('ON' if hle_boot else 'OFF'),
        '-DGCNLLR_FIRMWARE_NATIVE_DIR='+(str(generated.resolve()) if generated else ''),
        '-DGCNLLR_FIRMWARE_HEADER_DIR='+(str(Path(before.get('caller_services',{}).get('header_directory',generated)).resolve()) if generated else ''),
        '-DGCNLLR_FIRMWARE_CHUNK_MANIFEST='+(str((generated/'chunk-sources.json').resolve()) if firmware_services in ('sdk','native-gx','native-gx-inline','module-native') else ''),
        '-DGCNLLR_FIRMWARE_PROVIDER_DIR='+str(provider_root(False) or ''),
        '-DGCNLLR_FIRMWARE_SERVICES='+('ON' if firmware_services in ('sdk','native-gx','native-gx-inline','module-native') else 'OFF'),
        '-DGCNLLR_FIRMWARE_NATIVE_GX='+('ON' if firmware_services in ('native-gx','native-gx-inline') else 'OFF'),
        '-DGCNLLR_FIRMWARE_INLINE_GX='+('ON' if firmware_services=='native-gx-inline' else 'OFF'),
        '-DGCNLLR_LOCAL_FIRMWARE_SERVICES='+('ON' if firmware_services=='module-native' else 'OFF'),
        '-DGCNLLR_FIRMWARE_NATIVE_GX_DIR='+(str(native_gx_dir) if native_gx_dir else ''),
        '-DGCNLLR_FIRMWARE_ACCESS='+firmware_access,
        '-DGCNLLR_FIRMWARE_TIMING='+firmware_timing,
        '-DGCNLLR_FIRMWARE_SAMPLER='+firmware_sampler,
        '-DGCNLLR_FIRMWARE_CPU_MODULE='+('ON' if firmware_cpu=='module' else 'OFF'),
        '-DGCNLLR_PYTHON_EXECUTABLE='+sys.executable,
        '-DGCNLLR_APPLOADER_NATIVE_DIR='+(str(apploader.resolve()) if apploader else ''),
        '-DGCNLLR_NATIVE_CYCLE_CAP='+str(cycle_cap),
        '-DGCNLLR_SCHEDULER_PROVIDER='+scheduler,
        '-DGCNLLR_SERVICE_STACK='+service_stack,
        '-DGCNLLR_ASYNC_COPIES='+('ON' if streamed_copies else 'OFF'),
        '-DGCNLLR_COMPOSED_SCANOUT='+('ON' if composed_scanout else 'OFF'),
        '-DGCNLLR_REL_NATIVE_VIEW='+('ON' if native_rel=='observed' else 'OFF'),
        '-DGCNLLR_NATIVE_SDK='+('ON' if sdk_hle else 'OFF'),
        '-DGCNLLR_TITLE_MATH_HLE='+('ON' if title_math else 'OFF'),
        '-DGCNLLR_MEMORY_WATCH='+('ON' if memory_watch else 'OFF'),
        '-DGCNLLR_GX_FIFO_WORKER='+('ON' if fifo_worker else 'OFF'),
        '-DGCNLLR_GX_COOPERATIVE_VI='+('ON' if cooperative_vi else 'OFF'),
        '-DGCNLLR_GPU_RESOURCE_EPOCHS='+('ON' if resource_epochs else 'OFF'),
        '-DGCNLLR_GPU_VISIBLE_CACHE='+('ON' if gpu_visible_cache else 'OFF'),
        '-DGCNLLR_COPY_OWNER='+copy_owner,
        '-DGCNLLR_GX_SUBMISSION='+gx_submission,'-DGCNLLR_GX_COMPLETION='+gx_completion,'-DGCNLLR_NATIVE_PIPELINE='+('ON' if native_pipeline else 'OFF'),'-DGCNLLR_NATIVE_DRAW_SINK=OFF']
    configure.append('-DGCNLLR_GBA_LINK='+('ON' if gba_link else 'OFF'))
    if gba_link:
        gcmb = gba_link.get('gcmb', {})
        # Clear both cached values when an existing build returns to one download.
        code, offset = '', ''
        if 'secondary' in gcmb:
            code = str(int.from_bytes(gcmb['console_code'].encode('ascii'), 'little'))
            offset = str(gcmb['offset'])
        configure.extend(['-DGCNLLR_GBA_LINK_CODE='+code, '-DGCNLLR_GBA_STREAM_OFFSET='+offset])
        camera = gba_link.get("camera_backgrounds", [])
        if not isinstance(camera, list) or any(type(bg) is not int or not 0 <= bg <= 3 for bg in camera):
            raise ValueError("Invalid handheld camera backgrounds")
        configure.append('-DGCNLLR_GBA_CAMERA_MASK='+str(sum(1 << bg for bg in set(camera))))
        hud=gba_link.get("hud")
        layer,rows=4,0
        if hud is not None:
            layer,rows=hud["background"],hud["top_rows"]
            if (type(layer) is not int or not 0<=layer<=3 or
                    type(rows) is not int or not 1<=rows<=160):
                raise ValueError("Handheld HUD requires a background from 0 to 3 and 1 to 160 top rows")
        configure.extend(['-DGCNLLR_GBA_HUD_BACKGROUND='+str(layer),
            '-DGCNLLR_GBA_HUD_ROWS='+str(rows),
            '-DGCNLLR_GBA_CARTRIDGE='+('gcmb' if 'gcmb' in gba_link else gba_link.get('cartridge','')),
            '-DGCNLLR_GBA_PAD_PORTS='+str(gba_link.get('gcmb',{}).get('pad_ports',15)),
            '-DGCNLLR_GBA_PROGRAM='+str(work/'gba'),
            '-DGCNLLR_GBA_ROOT='+os.environ.get('GCNLLR_GBA_ROOT',''),
            '-DGCNLLR_GBA_ACCESSORY_PORT='+str(gba_link.get('accessory_port',0)),
            '-DGCNLLR_GBA_PORTS='+str(gba_link['ports']),
            '-DGCNLLR_GBA_ID='+gba_link['sha256']])
    configure.append('-DGCNLLR_FUNCTION_NATIVE_SOURCES='+(str(function_manifest) if function_manifest else ''))
    configure.append('-DGCNLLR_NATIVE_THP_VIDEO='+('ON' if native_thp_video else 'OFF'))
    configure.append('-DGCNLLR_GAME_STATE='+('ON' if game_state else 'OFF'))
    configure += ['-DCMAKE_BUILD_TYPE='+build_type,'-DGCNLLR_DEVELOPMENT='+('ON' if development else 'OFF')]
    configure.extend(('-DGCNLLR_RECOMP_NETPLAY='+('ON' if netplay else 'OFF'),
                      '-DGCNLLR_RECOMP_NET_ROOT='+(str(net_root) if net_root else '')))
    if function_manifest:
        configure.append('-DGCNLLR_FUNCTION_STACK_SPANS='+('ON' if function_stack_spans else 'OFF'))
    object_cache_record=None
    if shared_objects:
        env,cache_arguments,object_cache_record=prepare_object_cache(shared_objects,env,work,logs/'ccache-stats.log',
            directory/'CMakeCache.txt')
        configure+=cache_arguments
    else:
        configure+=cleared_object_cache_arguments(directory/'CMakeCache.txt')
    if not (directory/'CMakeCache.txt').is_file():
        configure += ['-DCMAKE_C_COMPILER='+env.get('CC','cc'),'-DCMAKE_CXX_COMPILER='+env.get('CXX','c++'),
            '-DCMAKE_C_FLAGS=-march=x86-64',
            '-DCMAKE_CXX_FLAGS=-march=x86-64','-DBUILD_TESTING=OFF',
            '-DCMAKE_EXE_LINKER_FLAGS=','-DCMAKE_SHARED_LINKER_FLAGS=']
    run(configure,env=env,log=logs/'configure-native-system.log')
    if graphics == 'aurora':
        recipe_abi_path = directory/'gcnllr-services/renderer-recipe-abi.json'
        renderer_recipe_abi = configured_recipe_abi(recipe_abi_path, recipe_selection)
    function_identity = function_source_identity(directory, function_manifest) if function_manifest else None
    derived=[directory/'gcnllr-system/dsp_input_identity.h']
    if dsp=='hle':derived.append(directory/'gcnllr-dsp/adapted/ROM.cpp')
    derived.extend(configured_tools(directory,env))
    derived_audio={str(path):digest(path) for path in derived}
    run([cmake,'--build',directory,'--target','gcnllr-native-reset','--parallel',jobs],
        env=env,log=logs/'build-native-system.log')
    if object_cache_record:
        object_cache_record['result']=object_cache_summary(object_cache_record['stats_log'])
    if generated and firmware_identity(generated) != before:
        raise RuntimeError('Firmware identity changed during compilation')
    if apploader and firmware_identity(apploader,'apploader-native.json')!=app_before:
        raise RuntimeError('Apploader identity changed during compilation')
    if machine_sources() != own_sources:
        raise RuntimeError('Machine sources changed during compilation; rerun the build to verify the current candidate')
    if graphics == 'aurora':
        if renderer_recipe_contract(render_pipeline=render_pipeline, gpu_frame_packets=gpu_frame_packets,
                                    core_source=core_source) != recipe_selection:
            raise RuntimeError('Renderer recipe ABI sources changed during compilation; rerun the build')
        configured_recipe_abi(recipe_abi_path, recipe_selection)
    if function_manifest and function_source_identity(directory, function_manifest)!=function_identity:
        raise RuntimeError('Function-native compile inputs changed during compilation')
    if scheduler_inputs(dependency,scheduler,service_stack,firmware_services)!=scheduler_before:
        raise RuntimeError('Scheduler source inputs changed during compilation')
    if audio_inputs(dependency,dsp,bios,dsp_aot_dir,before)!=audio or any(digest(Path(path))!=sha for path,sha in derived_audio.items()):
        raise RuntimeError('Audio engine/catalog/input identity changed during compilation')
    if native_gx_before:
        for name,sha in {**native_gx_before['inputs'],**native_gx_before['outputs']}.items():
            if digest(Path(name))!=sha:raise RuntimeError('Native GX source changed during compilation: '+name)
    execution_profile=next((line.split('=',1)[1] for line in (directory/'CMakeCache.txt').read_text().splitlines() if line.startswith('GCNLLR_EXECUTION_PROFILE:')),'unknown')
    build_kind='qa' if execution_profile=='qa-stop-on-miss' else 'development' if development else 'player'
    executable = directory/('gcnllr-system/gcnllr-native-reset'+('-qa' if execution_profile=='qa-stop-on-miss' else '')+'.exe')
    if not executable.is_file(): raise FileNotFoundError(executable)
    runtime = copy_runtime(directory,executable.parent,graphics)
    write_json(work/'recompcore-system/native-build.json',{
        'executable':str(executable),'sha256':digest(executable),'firmware':before,
        'apploader':app_before,'firmware_native_gx':native_gx_before,
        'runtime_libraries':runtime,
        'renderer_recipe_abi':renderer_recipe_abi,
        'renderer_recipe_abi_inputs':{name:recipe_selection[name] for name in ('variant','source_sha256')}
            if graphics == 'aurora' else None,
        # Every renderer mode's recipe ABI, so Play (a staged launcher carries
        # no renderer sources) can name the mode a legacy seed belongs to.
        'renderer_recipe_variants':known_recipe_variants(core_source) if graphics == 'aurora' else None,
        'object_cache':object_cache_record,
        'bluewake':bluewake,'recompcore':head,
        'machine_sources':own_sources,'native_pipeline':native_pipeline,
        'memory_ownership':memory,
        'audio':audio,
        'audio_derived_inputs':{'files':derived_audio,'verified_after_build':True},
        'scheduler':scheduler_before,
        'configuration':{'graphics':graphics,'gpu_copies':gx_copies,'gx_copies_source':gx_copies_source,
            'copy_owner':copy_owner,'protected_xfb_memory':protected_xfb_memory,'gpu_frame_packets':gpu_frame_packets,'gx_one_copy':gx_one_copy,
            'title_cpu':'function-native' if function_manifest else 'chassis',
            'function_native_sources':function_identity,
            'build_type':build_type,'development':development,
            'build_kind':build_kind,'execution_profile':execution_profile,
            'function_stack_spans':function_stack_spans,
            'native_thp_video':native_thp_video,
            'game_state':game_state,
            'render_pipeline':render_pipeline,
            'vertex_preparation':vertex_preparation,'compiled_surfaces':compiled_surfaces,'persistent_geometry':persistent_geometry,'direct_display_copy':direct_display_copy,
            'firmware_sampler':firmware_sampler,
            'gx_submission':gx_submission,
            'scanout_interpolation':graphics=='aurora' and gx_submission=='queued',
            'fixed_display_aspect':graphics=='aurora',
            'keyboard_mouse':graphics=='aurora' and bool(function_manifest and
                'set(DR_NATIVE_KEYBOARD_MOUSE_SOURCE ' in function_manifest.read_text(encoding='utf-8')),
            'gba_link':gba_link,
            'netplay':netplay,
            'netplay_input_replay':netplay and not game_state,
            'gx_completion':gx_completion,
            'service_stack':service_stack,
            'gx_worker':'threaded' if fifo_worker else 'synchronous',
            'gx_sync':'cooperative' if cooperative_vi else 'barrier',
            'firmware_blocks':firmware_blocks,
            'firmware_services':firmware_services,
            'firmware_gx_group':firmware_gx_group,
            'firmware_access':firmware_access,
            'firmware_timing':firmware_timing,
            'firmware_preparation':'owned-layout' if firmware_timing=='bounded' else 'repeated-layout',
            'boot':'hle' if hle_boot else 'ipl',
            'firmware_cpu':firmware_cpu,
            'scheduler':scheduler,'native_rel':native_rel,'dsp':dsp,'sdk':'hle' if sdk_hle else 'lle',
            'title_math':title_math,'memory_cache':'resources' if resource_epochs else 'watch' if memory_watch else 'visible' if gpu_visible_cache else 'hash'},
        'native_cycle_cap':cycle_cap,'native_device_deadlines':True,'native_boot_chassis':True,'native_inline_boundary':True,
        'providers':{'cpu':'RecompCore native ABI6','clock':'BlueWake cycle_domain',
            'firmware_cpu':'none' if hle_boot else 'shared fixed CPU/MEM1 native module' if firmware_cpu=='module' else 'reference native bodies',
            'native_rel':'observed-native-v1' if native_rel=='observed' else 'checked-host',
            'firmware':'HLE disc boot/EXI' if hle_boot else 'real ROM/EXI','audio':'common AI/ARAM/AID; DSP='+dsp,
            'firmware_execution':'native disc bootstrap' if hle_boot else ('native block-budget timing, observed lean RAM/deadlines, return ranges and coalesced coverage' if firmware_blocks=='behaviour-memory' else
                'native block-budget timing, return ranges and coalesced coverage' if firmware_blocks=='behaviour' else
                'native prepaid blocks with observed lean RAM/deadlines' if firmware_blocks=='lean-memory' else
                'native prepaid blocks with observation/exit PC' if firmware_blocks=='lean' else
                'PC-preserving prepaid native blocks' if firmware_blocks=='prepared' else 'original static native bodies'),
            'firmware_services':'none' if hle_boot else 'native SDK/GX group inside fixed CPU/MEM1 module' if firmware_services=='module-native' else 'verified whole-function local-register GX plus native BIOS caller group' if firmware_services in ('native-gx','native-gx-inline') else 'guarded native BIOS font/GX/math caller group' if firmware_services in ('sdk','native-gx','native-gx-inline') else 'original native BIOS bodies',
            'firmware_access':'observed direct MEM1 spans and native stores' if firmware_access=='spans' else 'checked general memory access',
            'graphics':('native GX/Aurora with device GP/CP/PE and VI scanout' if graphics=='aurora' else
                        'software-gx-abi10-serial-eager-v1 with sdl3-display2-owner-yuy2-v1 and machine CP/PE/VI'),
            'graphics_translation':'cooperating FIFO worker' if fifo_worker else 'synchronous FIFO',
            'graphics_synchronization':('synchronous software completion' if graphics=='software' else
                'ordered streamed GPU completion; demand RAM publication; native VI composition' if composed_scanout else
                'ordered streamed batches at earned GPU boundaries' if streamed_copies else
                'nonblocking PE completion + completed scanout/recording ownership' if cooperative_vi else 'full observation barriers'),
            'xfb_memory':('retained display color with demand guest bytes' if gpu_owned_display else
                'immutable GPU generations with CPU/DMA observations' if resident_xfb else 'eager MEM1 materialization'),
            'xfb_ownership':'bounded GPU slices with masked observation' if copy_owner=='sliced' else 'whole-copy materialization floor',
            'graphics_completion':('ordered immutable display and texture generations' if gpu_owned_textures else
                'ordered immutable display generation and eager texture completion' if gpu_owned_display else
                'ordered immutable generation; physical wait on observation' if gx_completion=='owned' else 'physical host GPU completion'),
            'graphics_submission':('ordered copy encoding and queued in-packet VI' if gx_submission=='queued' else
                'ordered in-packet GPU encoding with observation submission' if gx_submission=='batched' else 'segmented copy submission floor'),
            'texture_copy_memory':('retained GPU textures bound or viewed by matching draws; MEM1 bytes on actual observation'
                if gpu_owned_textures else 'immutable GPU tile rows; exact I4/I8/RGB565/RGBA8 and Z16-to-IA8 views before RAM observation'
                if resident_xfb and not gpu_owned_display else 'eager MEM1 materialization'),
            'sdk':'native matrix/vector/J3D' if sdk_hle else 'original native guest bodies',
            'title_math':'optional title-native geometry/math' if title_math else 'original native guest bodies',
            'memory_generations':'host write-watch with actual-content fallback' if memory_watch else 'actual-content hashing'},
        'gpu_texture_generations':('software reads current MEM1' if graphics=='software' else
            'observed writes with exact refresh' if resource_epochs else
            'cache-flush/device-write publication' if gpu_visible_cache else 'actual-content hashing'),
        'qualification':'unverified native-system bring-up; no BIOS menu or performance claim'})
    return executable


# Title manifests declare these selections by the option names below, with
# underscores (title.json build.selections). Paths, parallelism, quality and
# the development profile belong to the build entry, never to a title.
SELECTION_EXCLUDED=('work_root','firmware_native','apploader_native','function_native_sources','jobs',
    'quality','development','dsp_aot_dir','bios','netplay','recomp_net_root','native_thp_video','title',
    'object_cache','object_cache_size')


def add_selection_arguments(parser):
    parser.add_argument('--cycle-cap',type=int,default=16384)
    parser.add_argument('--scheduler',choices=('immediate','lagged'),default='immediate',help='Build-time device scheduler; lagged is the unqualified HLE candidate')
    parser.add_argument('--xfb-memory',choices=('checked','protected'),default='checked',
        help='Observe retained XFB through checked CPU access or protected raw Windows views')
    parser.add_argument('--native-rel',choices=('checked','observed'),default='checked',help='Build-time REL validation/dispatch provider; observed requires a compatible native module')
    parser.add_argument('--sdk',choices=('hle','lle'),default='hle')
    parser.add_argument('--title-math',action=argparse.BooleanOptionalAction,default=False,help='Test the title module optional geometry/math provider')
    parser.add_argument('--memory-cache',choices=('auto','resources','watch','hash','visible'),default='auto')
    parser.add_argument('--gx-worker',choices=('threaded','synchronous'),default='threaded')
    parser.add_argument('--gx-sync',choices=('barrier','cooperative'),default='barrier')
    parser.add_argument('--gx-one-copy',action=argparse.BooleanOptionalAction,default=None,
        help='Feed gather writes directly into guarded host-native command storage')
    parser.add_argument('--gx-frame-packets',action=argparse.BooleanOptionalAction,default=None,
        help='Queue GPU-owned display and texture copies together until the consuming frame or a real byte observer')
    parser.add_argument('--gx-copies',choices=('auto',*GX_COPY_MODES),default='auto',
        help='EFB copy ownership; auto is gpu-owned on Aurora unless another selection requires eager copies')
    parser.add_argument('--copy-owner',choices=('auto','whole','sliced'),default='auto',help='Build-time ownership; whole retains the other composed GPU optimizations')
    parser.add_argument('--gx-submission',choices=('segmented','batched','queued'),default='segmented',help='Build-time graphics packet and resource publication provider')
    parser.add_argument('--gx-completion',choices=('physical','owned'),default='physical',help='Build-time PE completion provider; owned retains physical waits on actual observations')
    parser.add_argument('--service-stack',choices=('coupled','independent','native-video','native-memory'),default=None)
    parser.add_argument('--firmware-blocks',choices=('reference','prepared','lean','lean-memory','behaviour','behaviour-memory'),default='reference')
    parser.add_argument('--firmware-services',choices=('original','sdk','native-gx','native-gx-inline','module-native'),default='original')
    parser.add_argument('--firmware-gx-group',choices=('entries','closures'),default='entries',help='Experimental complete native GX call groups, including verified helper bodies')
    parser.add_argument('--firmware-access',choices=('checked','spans'),default='checked')
    parser.add_argument('--firmware-sampler',choices=('reference','native'),default='reference')
    parser.add_argument('--firmware-timing',choices=('strict','bounded'),default='strict',help='Experimental bounded native operations, with full guest-cycle charge and deferred interior events')
    parser.add_argument('--persistent-geometry',action=argparse.BooleanOptionalAction,default=None,
        help='Retain GX geometry across frames using visible memory epochs')
    parser.add_argument('--function-stack-spans',action=argparse.BooleanOptionalAction,default=None,
        help='One ordinary RAM admission check for each generated stack access span (default: on for function-native builds)')
    parser.add_argument('--compiled-surfaces',action=argparse.BooleanOptionalAction,default=False,help='Compile geometry-only display lists into reusable host surfaces')
    parser.add_argument('--direct-display-copy',action=argparse.BooleanOptionalAction,default=False,
                        help='Encode eager display copies directly from the resolved Aurora EFB')
    parser.add_argument('--vertex-preparation',choices=('planned','reference'),default='planned')
    parser.add_argument('--render-pipeline',choices=('auto','retail','packet'),default='auto',help='Native Aurora command/batch owner by default; packet is a legacy comparison')
    parser.add_argument('--firmware-cpu',choices=('reference','module'),default='reference')
    parser.add_argument('--graphics',choices=('aurora','software'),default='aurora',help='Build-selected graphics provider; software selects its synchronous eager group')
    parser.add_argument('--dsp',choices=('hle','aot','interpreter-development'),default='hle')
    parser.add_argument('--native-pipeline',action=argparse.BooleanOptionalAction,default=False,help='Experimental consolidated draw and FIFO ingress provider')
    parser.add_argument('--game-state',action=argparse.BooleanOptionalAction,default=False,help='Build current-build block-native checkpoints')
    return parser


def selection_keywords(args) -> dict:
    """Map parsed selections onto build() keywords; one mapping for CLI and titles."""
    return dict(cycle_cap=args.cycle_cap,sdk_hle=args.sdk=='hle',title_math=args.title_math,
        resource_epochs=None if args.memory_cache=='auto' else args.memory_cache=='resources',
        memory_watch=args.memory_cache=='watch',fifo_worker=args.gx_worker=='threaded',
        gpu_visible_cache=args.memory_cache=='visible',cooperative_vi=args.gx_sync=='cooperative',
        graphics=args.graphics,dsp=args.dsp,
        scheduler=args.scheduler,native_rel=args.native_rel,service_stack=args.service_stack,
        firmware_blocks=args.firmware_blocks,
        firmware_services=args.firmware_services,firmware_cpu=args.firmware_cpu,
        copy_owner=args.copy_owner,gx_submission=args.gx_submission,
        firmware_access=args.firmware_access,gx_completion=args.gx_completion,native_pipeline=args.native_pipeline,
        firmware_gx_group=args.firmware_gx_group,firmware_timing=args.firmware_timing,
        render_pipeline=args.render_pipeline,vertex_preparation=args.vertex_preparation,
        firmware_sampler=args.firmware_sampler,compiled_surfaces=args.compiled_surfaces,
        direct_display_copy=args.direct_display_copy,gx_copies=args.gx_copies,
        protected_xfb_memory=args.xfb_memory=='protected',
        gpu_frame_packets=args.gx_frame_packets,gx_one_copy=args.gx_one_copy,
        persistent_geometry=args.persistent_geometry,function_stack_spans=args.function_stack_spans,
        game_state=args.game_state)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--work-root', required=True)
    parser.add_argument('--firmware-native', type=Path)
    parser.add_argument('--apploader-native', type=Path)
    parser.add_argument('--function-native-sources', type=Path,
                        help='Build the host-function DOL and REL manifest produced by the title')
    parser.add_argument('--jobs', type=int, default=2)
    parser.add_argument('--quality',choices=('quick','release'),default='quick')
    parser.add_argument('--development',action='store_true')
    parser.add_argument('--dsp-aot-dir',type=Path,help='Private catalog with original parent preparation.json; required for AOT')
    parser.add_argument('--bios',type=Path,help='Original BIOS directory; required by floor DSP engines')
    parser.add_argument('--netplay',action='store_true',help='Build the shared Recomp Net delay-sync provider')
    parser.add_argument('--recomp-net-root',type=Path,help='Use a local Recomp Net checkout with startup profile negotiation')
    parser.add_argument('--native-thp-video', action='store_true', help='Use the host THP decoder at verified title call sites')
    parser.add_argument('--title',type=Path,help='Optional title-owned firmware provider manifest')
    parser.add_argument('--object-cache',type=Path,help='Shared ccache directory for compiled objects (default: $GCNLLR_OBJECT_CACHE; none)')
    parser.add_argument('--object-cache-size',help='Object cache size bound, e.g. 20G (default: $GCNLLR_OBJECT_CACHE_SIZE or 20G)')
    add_selection_arguments(parser)
    args = parser.parse_args()
    if args.title:
        from title_providers import configure
        configure(args.title)
    if args.jobs < 1: parser.error('jobs must be positive')
    print(build(work_root(args.work_root), args.firmware_native, args.jobs,args.apploader_native,
        dsp_aot_dir=args.dsp_aot_dir,bios=args.bios,function_native_sources=args.function_native_sources,
        build_type='Release' if args.quality=='release' else 'Debug',development=args.development,
        netplay=args.netplay,recomp_net_root=args.recomp_net_root,native_thp_video=args.native_thp_video,
        object_cache=args.object_cache,object_cache_size=args.object_cache_size,
        **selection_keywords(args)))


if __name__ == '__main__': main()
