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

def require_complete_firmware(firmware):
    """The BIOS CPU module compiles the complete firmware: ROM sections plus the
    stage two and exception vectors a real reset boot installs. Fail before any
    host build when only the ROM-section generation is available."""
    from recompcore_build import firmware_identity
    stage=firmware_identity(firmware).get('stage')
    if stage!='complete':
        raise ValueError('Title build selection firmware_cpu=module needs the complete firmware generation '
            '(post-DMA stage two and exception vectors captured from a real reset boot); this build has the '+
            str(stage)+' generation. Pass a complete generation with --firmware-native.')

def build_firmware_module(work,firmware,jobs,options):
    """Build the BIOS CPU module with the shared native toolchain; return its receipt."""
    import firmware_cpu_build
    root=work/'firmware-cpu';built=root/'module-src'/'built.json'
    if built.is_file() and _module_current(built,options):return built
    if root.exists():shutil.rmtree(root)
    root.mkdir(parents=True)
    return firmware_cpu_build.build(work,firmware,root/'module-src',root/'module-build',jobs,
        options['blocks'],options['native_gx_inline'],options['local_services'])

def verify_firmware_module(built,options,host):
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
    return {'receipt':str(built),'sha256':value['sha256'],**expected}

def build(title,disc,bios,work,jobs=2,quality='quick',cache=None,firmware=None,*,development=False,selections=None):
    import title_generation
    title=title.resolve(strict=True);profile=json.loads(title.read_text(encoding='utf-8'));work=work.resolve();work.mkdir(parents=True,exist_ok=True)
    cache=(cache or work.parent/'.gcnllr-cache').resolve();cache.mkdir(parents=True,exist_ok=True)
    from title_providers import configure as configure_providers
    configure_providers(title)
    title_generation.configure(title)
    recipe=profile['build']['recipe']
    import title_selections
    # Build-entry selections replace the title declaration for this build;
    # the receipt records them and release packaging refuses such a build.
    overridden=dict(selections or {})
    declared=title_selections.declared(profile)
    selections={**declared,**overridden}
    generation=title_selections.generation(profile,selections)
    module_options=None
    if recipe in ('function-native','firmware-native'):
        keywords=title_selections.host_keywords(selections)
        # firmware_cpu=module: this script builds the BIOS CPU module too.
        module_options=firmware_module_options(keywords)
    elif recipe=='block-native':
        import native_title
        forwarded=title_selections.block_argv(selections,native_title.parser())
    if recipe!='firmware-native':title_generation.prepare(disc,work,include_rels=True)
    compiler,descrambler=build_compiler(cache,jobs)
    if recipe=='block-native':
        command=[sys.executable,str(ROOT/'tools/native_title.py'),'--framework',str(ROOT),'--profile',str(title),
            '--work-root',str(work),'--disc',str(disc),'--bios',str(bios),'--jobs',str(jobs),'--quality',quality,
            '--cache',str(cache)]
        if development:command.append('--development')
        subprocess.run(command+forwarded,check=True)
    elif recipe=='function-native':
        from recompcore_firmware import prepare as prepare_firmware
        from recompcore_apploader import prepare as prepare_apploader
        from recompcore_build import build as build_host
        from source_checkout import checkout_exact
        annotations=checkout_exact(cache/'annotations'/profile['annotation_commit'],
            profile['annotation_repository'],profile['annotation_commit'])
        functions=title_generation.native_functions(work,compiler,annotations,**generation)
        donor_compiler=build_donor_compiler(cache,jobs)
        firmware=firmware or prepare_firmware(cache,bios/'ipl.bin',donor_compiler,descrambler,jobs=jobs)
        if module_options:require_complete_firmware(firmware)
        app=prepare_apploader(work,donor_compiler,work/'apploader.img',jobs)
        build_host(work,firmware,jobs,app,bios=bios,function_native_sources=functions,
            build_type='Release' if quality=='release' else 'Debug',development=development,
            netplay=bool(profile['application'].get('netplay',False)),
            native_thp_video=generation['native_thp_video'],**keywords)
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
        firmware=firmware or prepare_firmware(cache,original,donor_compiler,descrambler,jobs=jobs)
        if module_options:require_complete_firmware(firmware)
        build_host(work,firmware,jobs,bios=bios,
            build_type='Release' if quality=='release' else 'Debug',development=development,**keywords)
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
    # Every declared selection must be what the host build actually used.
    host_receipt=json.loads((work/'recompcore-system/native-build.json').read_text(encoding='utf-8'))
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
        title_selections.verify(selections,host_receipt,generated),generation,overridden)
    if module_options:
        receipt['selections']['firmware_module']=verify_firmware_module(receipt['native_module'],module_options,host_receipt)
    elif receipt.get('native_module'):
        raise ValueError('A BIOS CPU module was produced without firmware_cpu=module')
    from shared_tools import ROOT as shared_tool_root
    receipt['compiled_sources']={name:subprocess.check_output(['git','-C',str(path),'rev-parse','HEAD'],text=True).strip()
        for name,path in (('title',title.parent),('engine',ROOT),('shared_runtime',shared_tool_root.parent))}
    write_json(receipt_path,receipt)
    env,options=select(environment(work));cmake=shutil.which('cmake',path=env['PATH'])
    launcher=work/'launcher';kind='Release' if quality=='release' else 'Debug'
    configure=[cmake,'-S',title.parent,'-B',launcher,'-G','Ninja','-DCMAKE_BUILD_TYPE='+kind,
        '-DGCNLLR_ENGINE_SOURCE_DIR='+str(ROOT),'-DGCNLLR_TITLE_WORK_ROOT='+str(work),'-DGCNLLR_TITLE_FIRMWARE_DIR='+str(bios),*options]
    if os.environ.get('RECOMP_UI_ROOT'):configure.append('-DRECOMP_UI_ROOT='+os.environ['RECOMP_UI_ROOT'])
    if os.environ.get('GCNLLR_CORE_SOURCE_DIR'):configure.append('-DGCNLLR_CORE_SOURCE_DIR='+os.environ['GCNLLR_CORE_SOURCE_DIR'])
    run(configure,env=env,log=work/'logs/launcher-configure.log')
    run([cmake,'--build',launcher,'--target','gcnllr-title-app','--parallel',jobs],env=env,log=work/'logs/launcher-build.log')
    return launcher
