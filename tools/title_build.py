# SPDX-License-Identifier: MIT
"""One GameCube build path; consumers provide original identity, data and hooks."""
import json,os,shutil,subprocess,sys
from pathlib import Path
from common import ROOT,digest,environment,run,write_json
from native_toolchain import select

def build_compiler(cache,jobs):
    env,options=select(environment(cache))
    cmake=shutil.which('cmake',path=env['PATH'])
    if not cmake:raise RuntimeError('Install CMake and Ninja')
    directory=cache/'compiler'
    command=[cmake,'-S',ROOT,'-B',directory,'-G','Ninja','-DGCNLLR_PROFILE=player',
        '-DBUILD_TESTING=OFF','-DCMAKE_BUILD_TYPE=Release',*options,
        '-DCMAKE_RUNTIME_OUTPUT_DIRECTORY='+(directory/'bin').as_posix()]
    for name in ('GCNLLR_CORE_SOURCE_DIR','GCNLLR_POWERPC_SOURCE_DIR'):
        if os.environ.get(name):command.append('-D'+name+'='+os.environ[name])
    run(command,env=env,log=cache/'logs/compiler-configure.log')
    run([cmake,'--build',directory,'--target','dolrecomp','ipl_descramble','--parallel',jobs],env=env,log=cache/'logs/compiler-build.log')
    suffix='.exe' if os.name=='nt' else ''
    return directory/'bin'/('dolrecomp'+suffix),directory/'bin'/('ipl_descramble'+suffix)

def build_donor_compiler(cache,jobs):
    from source_checkout import checkout_exact
    lock=json.loads((ROOT/'third_party/bluewake/config/dependencies.lock.json').read_text())
    row=next(value for value in lock['dependencies'] if value['id']=='dolrecomp')
    source=checkout_exact(cache/'source'/row['sha'],row['url'],row['sha'])
    env,options=select(environment(cache));cmake=shutil.which('cmake',path=env['PATH'])
    directory=cache/'recompcore-compiler'
    run([cmake,'-S',source,'-B',directory,'-G','Ninja','-DCMAKE_BUILD_TYPE=Release',*options,
        '-DDOLRECOMP_ENABLE_LLVM=OFF','-DDOLRECOMP_WARNINGS_AS_ERRORS=OFF',
        '-DCMAKE_RUNTIME_OUTPUT_DIRECTORY='+(directory/'bin').as_posix()],env=env,log=cache/'logs/recompcore-compiler-configure.log')
    run([cmake,'--build',directory,'--target','dolrecomp','--parallel',jobs],env=env,log=cache/'logs/recompcore-compiler-build.log')
    return directory/'bin'/('dolrecomp.exe' if os.name=='nt' else 'dolrecomp')

def firmware_module_options(keywords):
    """The BIOS CPU module a title's firmware selections require, or None."""
    if keywords['firmware_cpu']!='module':return None
    services=keywords['firmware_services']
    return {'blocks':keywords['firmware_blocks'],
            'native_gx_inline':services in ('native-gx-inline','module-native'),
            'local_services':services=='module-native'}

def _module_current(built,options):
    """A retained module is reused only while every recorded input is unchanged."""
    try:
        value=json.loads(built.read_text(encoding='utf-8'))
        configuration=value['configuration']
        if (configuration.get('firmware_blocks'),configuration.get('native_gx_inline'),
            configuration.get('local_services'))!=(options['blocks'],options['native_gx_inline'],options['local_services']):
            return False
        preparation=json.loads(Path(value['preparation']['path']).read_text(encoding='utf-8'))
        recorded={**value['source_inputs'],**value['firmware']['inputs'],**value['firmware']['outputs']}
        if preparation.get('local_services'):
            recorded.update(preparation['local_services']['inputs']);recorded.update(preparation['local_services']['outputs'])
        recorded[value['preparation']['path']]=value['preparation']['sha256']
        recorded[value['module']]=value['sha256']
        return all(Path(name).is_file() and digest(Path(name))==sha for name,sha in recorded.items())
    except (OSError,KeyError,TypeError,ValueError):
        return False

def complete_firmware(cache,bios,jobs,donor_compiler,descrambler):
    """Derive the complete firmware generation from the player's own IPL.

    The reference machine runs a real reset of that IPL headlessly (no window,
    audio device, controller or network): once to the BS1-to-BS2 handoff and
    once until the firmware installs its system-call vector. Each run ends on
    that completion condition and fails if it is not reached within the
    capture's guest-block ceiling. The stage two and vectors it captured are
    then compiled with the ROM sections. Everything stays in the build cache,
    keyed by the IPL; nothing derived from it is committed."""
    from reference_build import ReferenceBuild
    from recompcore_firmware import prepare as prepare_firmware
    directory=bios if bios.is_dir() else bios.parent
    missing=[name for name in ('ipl.bin','dsp_rom.bin','dsp_coef.bin') if not (directory/name).is_file()]
    if missing:
        raise ValueError('firmware_cpu=module captures a real reset boot on the reference machine, which needs '+
            ', '.join(missing)+' in '+str(directory))
    ipl=directory/'ipl.bin'
    root=cache/'firmware-capture'/('ipl-'+digest(ipl)[:16])
    reference=ReferenceBuild(root,jobs,vulkan=False,coverage=True)
    reference.configure()
    reference.command('capture-tools',[reference.cmake,'--build',reference.build,'--parallel',jobs,
        '--target','dolrecomp','ipl_descramble'])
    reference.firmware(directory,link=False)
    proof=root/'reference/ipl.json'
    stamp=json.loads(proof.read_text(encoding='utf-8'))
    captured=Path(stamp['generated']).resolve().parents[1]
    generated=prepare_firmware(cache,ipl,donor_compiler,descrambler,post_dma=captured/'postdma.bin',
        vectors=captured/'lowmem.bin',bootstrap_receipt=proof,jobs=jobs)
    record={'inputs':stamp['identity']['firmware'],'receipt':{'path':str(proof),'sha256':digest(proof)},
        'runner':stamp['runner'],'captures':stamp['captures'],'logs':stamp['logs'],
        'bound':stamp['identity']['capture'],
        'generation':{'path':str(generated),'stamp_sha256':digest(generated.parents[1]/'firmware-native.json')}}
    return generated,record

def require_complete_firmware(firmware):
    """The BIOS CPU module compiles the complete firmware: ROM sections plus the
    stage two and exception vectors a real reset boot installs. Fail before any
    host build if a supplied --firmware-native generation lacks them."""
    from recompcore_build import firmware_identity
    stage=firmware_identity(firmware).get('stage')
    if stage!='complete':
        raise ValueError('Title build selection firmware_cpu=module needs the complete firmware generation '
            '(post-DMA stage two and exception vectors captured from a real reset boot); this build has the '+
            str(stage)+' generation.')

def build_firmware_module(work,firmware,jobs,options):
    """Build the BIOS CPU module with the shared native toolchain; return its receipt."""
    import firmware_cpu_build
    root=work/'firmware-cpu';built=root/'module-src'/'built.json'
    if built.is_file() and _module_current(built,options):return built
    if root.exists():shutil.rmtree(root)
    root.mkdir(parents=True)
    return firmware_cpu_build.build(work,firmware,root/'module-src',root/'module-build',jobs,
        options['blocks'],options['native_gx_inline'],options['local_services'])

# Exports the host's module loader requires of a BIOS CPU module
# (src/recompcore/module.c); local services add their service table.
MODULE_EXPORTS=('staticrecomp_get_module','gcnllr_firmware_module_v2','bluewake_set_edge_service',
    'bluewake_composite_guest_cpu','bluewake_composite_guest_mem1','bluewake_composite_set_gather_pipe',
    'bluewake_composite_set_gather_pipe_bytes','gcnllr_module_memory_v1','gcnllr_module_memory_mode_v1')

def module_exports(binary):
    """Names the native module exports, read with the shared toolchain's binutils."""
    env,_=select(environment(Path(binary).parent))
    if os.name=='nt':
        tool=shutil.which('objdump',path=env['PATH'])
        if not tool:raise RuntimeError('The shared toolchain has no objdump to verify module exports')
        text=subprocess.run([tool,'-p',str(binary)],capture_output=True,text=True,check=True).stdout
        table=text.split('[Ordinal/Name Pointer] Table',1)
        if len(table)!=2:raise ValueError('The native module has no export table')
        names=set()
        for line in table[1].splitlines()[1:]:
            parts=line.split()
            if parts and parts[0].startswith('['):names.add(parts[-1])
            elif names:break
        return names
    tool=shutil.which('nm',path=env['PATH'])
    if not tool:raise RuntimeError('The shared toolchain has no nm to verify module exports')
    text=subprocess.run([tool,'-D','--defined-only',str(binary)],capture_output=True,text=True,check=True).stdout
    return {line.split()[-1] for line in text.splitlines() if line.strip()}

def verify_firmware_module(built,options,host,firmware=None):
    """The module must be the provider the declared selections and host require."""
    value=json.loads(Path(built).read_text(encoding='utf-8'))
    configuration=value['configuration']
    expected={'firmware_cpu':'module','firmware_blocks':options['blocks'],
              'native_gx_inline':options['native_gx_inline'],'local_services':options['local_services']}
    actual={key:configuration.get(key) for key in expected}
    if actual!=expected or digest(Path(value['module']))!=value['sha256']:
        raise ValueError('The BIOS CPU module differs from the declared firmware selections: %r'%actual)
    if host['configuration'].get('firmware_cpu')!='module' or host['configuration'].get('firmware_blocks')!=options['blocks']:
        raise ValueError('The native host was not built for the BIOS CPU module')
    if firmware is not None:
        from recompcore_build import firmware_identity
        source=firmware_identity(firmware)
        hosted=host.get('firmware',{})
        keys=('ipl','post_dma','vectors')
        if (source.get('stage')!='complete' or hosted.get('stage')!='complete' or
            any(source['identity'].get(key)!=hosted.get('identity',{}).get(key) for key in keys)):
            raise ValueError('The native host and BIOS CPU module were built from different firmware generations')
    required=set(MODULE_EXPORTS)|({'gcnllr_firmware_services_v1'} if options['local_services'] else set())
    missing=sorted(required-module_exports(value['module']))
    if missing:raise ValueError('The BIOS CPU module lacks required exports: '+', '.join(missing))
    return {'receipt':str(built),'sha256':value['sha256'],'exports_checked':sorted(required),**expected}

def build(title,disc,bios,work,jobs=2,quality='quick',cache=None,firmware=None,*,boot=None,development=False,selections=None,
          object_cache=None,object_cache_size=None):
    import title_generation
    import object_cache as shared_objects
    # Opt-in shared compiled-object cache (GCNLLR_OBJECT_CACHE when not given).
    # Checked before any generation so a missing ccache fails at once.
    objects=shared_objects.resolve(object_cache,object_cache_size)
    if objects:shared_objects.require_launcher(select(environment(work.resolve()))[0])
    title=title.resolve(strict=True);profile=json.loads(title.read_text(encoding='utf-8'));work=work.resolve();work.mkdir(parents=True,exist_ok=True)
    cache=(cache or work.parent/'.gcnllr-cache').resolve();cache.mkdir(parents=True,exist_ok=True)
    from title_providers import configure as configure_providers
    configure_providers(title)
    manifest=profile['application'].get('pipeline_manifest')
    if manifest:
        from pipeline_cache import known_recipe_variants,select_seed_rows
        source=(title.parent/manifest).resolve(strict=True)
        if not source.is_relative_to(title.parent):raise ValueError('The recipe manifest must be inside the title')
    title_generation.configure(title)
    recipe=profile['build']['recipe']
    import title_selections
    boot=boot or title_selections.boot_provider(profile)
    if boot not in ('hle','ipl') or (recipe=='firmware-native' and boot!='ipl'):
        raise ValueError('Invalid boot provider for this title')
    if boot=='ipl' and not bios:
        raise ValueError('The original IPL boot provider requires --bios')
    if boot=='hle':
        if firmware:raise ValueError('--firmware-native requires --boot ipl')
        bios=None
    # Build-entry selections replace the title declaration for this build;
    # the receipt records them and release packaging refuses such a build.
    overridden=dict(selections or {})
    declared=title_selections.declared(profile)
    effective=title_selections.for_boot(declared,boot)
    selections={**effective,**overridden}
    generation=title_selections.generation(profile,selections)
    module_options=None;capture=None
    if recipe in ('function-native','firmware-native'):
        keywords=title_selections.host_keywords(selections)
        # firmware_cpu=module: this script builds the BIOS CPU module too.
        module_options=firmware_module_options(keywords)
    elif recipe=='block-native':
        import native_title
        forwarded=title_selections.block_argv(selections,native_title.parser())
    if boot=='hle' and (module_options or selections.get('firmware_cpu','reference')!='reference' or
                        selections.get('dsp','hle')!='hle' or selections.get('firmware_services','original')!='original'):
        raise ValueError('Original firmware or DSP providers require --boot ipl')
    if manifest:
        # A manifest recorded for another renderer mode (or a mode without
        # portable recipes) builds without a seed; a stale one for this mode fails.
        variants=known_recipe_variants
        _,notice=select_seed_rows(source,profile,title_selections.renderer_recipe_selection(profile,selections),
            variants=variants)
        if notice:print(notice,file=sys.stderr)
    if recipe!='firmware-native':title_generation.prepare(disc,work,include_rels=True)
    compiler,descrambler=build_compiler(cache,jobs)
    if recipe=='block-native':
        command=[sys.executable,str(ROOT/'tools/native_title.py'),'--framework',str(ROOT),'--profile',str(title),
            '--work-root',str(work),'--disc',str(disc),'--jobs',str(jobs),'--quality',quality,
            '--cache',str(cache)]
        if bios:command.extend(('--bios',str(bios)))
        if development:command.append('--development')
        # The block-native producer runs recompcore_build.py itself; it reads
        # the cache from the inherited environment.
        child=dict(os.environ)
        for name in (shared_objects.ENVIRONMENT,shared_objects.SIZE_ENVIRONMENT):child.pop(name,None)
        if objects:child.update({shared_objects.ENVIRONMENT:str(objects['directory']),shared_objects.SIZE_ENVIRONMENT:objects['max_size']})
        subprocess.run(command+forwarded,check=True,env=child)
    elif recipe=='function-native':
        from recompcore_firmware import prepare as prepare_firmware
        from recompcore_apploader import prepare as prepare_apploader
        from recompcore_build import build as build_host
        from source_checkout import checkout_exact
        # A decompilation is optional: without one the compiler recovers the
        # function map from the original DOL.
        annotations=checkout_exact(cache/'annotations'/profile['annotation_commit'],
            profile['annotation_repository'],profile['annotation_commit']) if profile.get('annotation_commit') else None
        functions=title_generation.native_functions(work,compiler,annotations,**generation)
        donor_compiler=build_donor_compiler(cache,jobs)
        if module_options and not firmware:
            firmware,capture=complete_firmware(cache,bios,jobs,donor_compiler,descrambler)
        if boot=='ipl':
            firmware=firmware or prepare_firmware(cache,bios if bios.is_file() else bios/'ipl.bin',
                donor_compiler,descrambler,jobs=jobs)
        if module_options:require_complete_firmware(firmware)
        app=prepare_apploader(work,donor_compiler,work/'apploader.img',jobs)
        def compile_host(manifest):
            return build_host(work,firmware,jobs,app,bios=bios,function_native_sources=manifest,
                build_type='Release' if quality=='release' else 'Debug',development=development,
                gba_link=profile['build'].get('gba_link'),
                netplay=bool(profile['application'].get('netplay',False)),
                native_thp_video=generation['native_thp_video'],**cache_keywords(objects),**keywords)
        spec = profile['build'].get('boot_rel')
        if spec and 'boot_producer' in json.loads((functions.parent/'identity.json').read_text()):
            from boot_rel import observe
            if boot != 'hle':
                raise ValueError('Prepare the boot REL with HLE disc boot first')
            observe(work, compile_host(functions), disc, spec)
            title_generation.prepare(disc, work, include_rels=True)
            functions = title_generation.native_functions(work, compiler, annotations, **generation)
            if 'boot_producer' in json.loads((functions.parent/'identity.json').read_text()):
                raise ValueError('Boot REL missing from final source manifest')
        compile_host(functions)
        host=work/'recompcore-system/native-build.json'
        host_value=json.loads(host.read_text(encoding='utf-8'));configuration=host_value['configuration']
        module=build_firmware_module(work,firmware,jobs,module_options) if module_options else None
        write_json(work/profile['application']['receipt'],{'runtime':'recompcore','native_host':str(host),
            'native_module':str(module) if module else None,'controller_profiles':True,
            'efb_supersampling':configuration['graphics']=='aurora'})
    elif recipe=='firmware-native':
        from recompcore_firmware import prepare as prepare_firmware
        from recompcore_build import build as build_host
        original=bios if bios.is_file() else bios/'ipl.bin'
        if disc is not None:raise ValueError('This title accepts the original IPL only')
        if digest(original)!=profile['input']['sha256'] or original.stat().st_size!=profile['input']['size']:
            raise ValueError('Choose the supported original GameCube IPL')
        donor_compiler=build_donor_compiler(cache,jobs)
        if module_options and not firmware:
            firmware,capture=complete_firmware(cache,bios,jobs,donor_compiler,descrambler)
        firmware=firmware or prepare_firmware(cache,original,donor_compiler,descrambler,jobs=jobs)
        if module_options:require_complete_firmware(firmware)
        build_host(work,firmware,jobs,bios=bios,
            build_type='Release' if quality=='release' else 'Debug',development=development,**cache_keywords(objects),**keywords)
        host=work/'recompcore-system/native-build.json'
        module=build_firmware_module(work,firmware,jobs,module_options) if module_options else None
        write_json(work/profile['application']['receipt'],{'runtime':'recompcore','native_host':str(host),
            'native_module':str(module) if module else None,'controller_profiles':True,'efb_supersampling':True})
    else:raise ValueError('Unknown native producer recipe')
    # The firmware producer can compile sources outside the title work tree.
    # Retain that actual cache root for the later release payload inspection.
    receipt_path=work/profile['application']['receipt']
    receipt=json.loads(receipt_path.read_text(encoding='utf-8'))
    receipt['build_cache']=str(cache)
    if recipe!='firmware-native':
        receipt['disc_content']=json.loads((work/'retail-rels/identity.json').read_text(encoding='utf-8'))['disc_content']
    # Every declared selection must be what the host build actually used.
    host_receipt=json.loads((work/'recompcore-system/native-build.json').read_text(encoding='utf-8'))
    if manifest:
        if 'renderer_recipe_abi' not in host_receipt:raise ValueError('The built runtime does not record its renderer recipe ABI')
        abi=host_receipt['renderer_recipe_abi']
        built=None if abi is None else {**abi,'variant':(host_receipt.get('renderer_recipe_abi_inputs') or {}).get('variant')}
        select_seed_rows(source,profile,built,variants=variants)
    generated=None
    if recipe=='function-native':
        identity=json.loads((functions.parent/'identity.json').read_text(encoding='utf-8'))
        state=None
        for line in (functions.parent/'dol/native_sources.cmake').read_text(encoding='utf-8').splitlines():
            if line.startswith('set(DR_NATIVE_INSTRUCTION_STATE '):state=line.split()[1].rstrip(')')=='ON'
        generated={'declared':generation,'options':identity.get('options',{}),'instruction_state':state}
    elif any(generation.values()):
        raise ValueError('Native frame-wait and THP bindings require the function-native recipe')
    receipt['selections']=title_selections.receipt(declared,
        title_selections.verify(selections,host_receipt,generated),generation,overridden,host_receipt)
    if host_receipt['configuration']['boot']!=boot:
        raise ValueError('The runtime boot provider differs from the requested build')
    receipt['selections']['boot']=boot
    receipt['selections']['inactive_ipl']={k:v for k,v in declared.items() if k not in effective}
    if module_options:
        receipt['selections']['firmware_module']=verify_firmware_module(receipt['native_module'],module_options,host_receipt,firmware)
        if capture:receipt['firmware_capture']=capture
    elif receipt.get('native_module'):
        raise ValueError('A BIOS CPU module was produced without firmware_cpu=module')
    from shared_tools import ROOT as shared_tool_root
    receipt['compiled_sources']={name:subprocess.check_output(['git','-C',str(path),'rev-parse','HEAD'],text=True).strip()
        for name,path in (('title',title.parent),('engine',ROOT),('shared_runtime',shared_tool_root.parent))}
    write_json(receipt_path,receipt)
    env,options=select(environment(work));cmake=shutil.which('cmake',path=env['PATH'])
    launcher=work/'launcher';kind='Release' if quality=='release' else 'Debug'
    configure=[cmake,'-S',title.parent,'-B',launcher,'-G','Ninja','-DCMAKE_BUILD_TYPE='+kind,
        '-DGCNLLR_ENGINE_SOURCE_DIR='+str(ROOT),'-DGCNLLR_TITLE_WORK_ROOT='+str(work),'-DGCNLLR_TITLE_FIRMWARE_DIR='+str(bios or ''),*options]
    launcher_cache=None
    if objects:
        # The launcher compiles engine and title sources only: plain launcher,
        # absolute paths, no base_dir.
        env,arguments,launcher_cache=shared_objects.prepare(objects,env,work,work/'logs/launcher-ccache-stats.log',
            launcher/'CMakeCache.txt')
        configure+=[argument for argument in arguments if argument.startswith('-DCMAKE_')]
    else:
        configure+=[argument for argument in shared_objects.cleared_arguments(launcher/'CMakeCache.txt')
                    if argument.startswith('-DCMAKE_')]
    if os.environ.get('RECOMP_UI_ROOT'):configure.append('-DRECOMP_UI_ROOT='+os.environ['RECOMP_UI_ROOT'])
    if os.environ.get('GCNLLR_CORE_SOURCE_DIR'):configure.append('-DGCNLLR_CORE_SOURCE_DIR='+os.environ['GCNLLR_CORE_SOURCE_DIR'])
    run(configure,env=env,log=work/'logs/launcher-configure.log')
    run([cmake,'--build',launcher,'--target','gcnllr-title-app','--parallel',jobs],env=env,log=work/'logs/launcher-build.log')
    native=json.loads((work/'recompcore-system/native-build.json').read_text(encoding='utf-8')).get('object_cache')
    if launcher_cache:launcher_cache['result']=shared_objects.summary(launcher_cache['stats_log'])
    receipt['object_cache']={'used':bool(objects),'native':native,'launcher':launcher_cache}
    write_json(receipt_path,receipt)
    return launcher


def cache_keywords(objects):
    """Host build arguments for a resolved object cache; none when unused."""
    return {'object_cache':objects['directory'],'object_cache_size':objects['max_size']} if objects else {}
