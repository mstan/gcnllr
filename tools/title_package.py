# SPDX-License-Identifier: MIT
"""Stage one title using the engine's launcher and verified runtime closure."""
import json,os,platform,shutil,sys
from pathlib import Path
from common import ROOT,digest,write_json
import title_runtime
import workflow_support as workflow
import artifact_closure
import release_policy
import bundle_python
import stage_player,shared_tools
import pipeline_cache

LISTENER_MARKERS=(b'[system-native] localhost debug-port=',b'invalid frame cost window')

def require_player_build(configuration,executable,*,purpose='release'):
    if configuration.get('build_type')!='Release':
        raise ValueError('Packaging requires an optimized Release build')
    if configuration.get('execution_profile')!='player' or 'qa' in executable.name.lower() or configuration.get('qa_stop_on_miss'):
        raise ValueError('QA runtimes cannot be released')
    # Inspect only the concrete listener's literals, never original game bytes.
    payload=executable.read_bytes()
    listener=any(marker in payload for marker in LISTENER_MARKERS)
    legacy_controls=configuration.get('review_controls',False) or configuration.get('build_kind')=='private-review'
    if (listener or legacy_controls) and configuration.get('development') is not True:
        raise ValueError('TCP controls require a development build, including private reviews')
    if purpose in ('release','prerelease'):
        if configuration.get('development') is not False:
            raise ValueError('Release packaging requires a player build with development disabled')
        if listener:
            raise ValueError('Release executable contains the private debug listener')

def declared_selections(profile,work,host,*,review=False):
    """The packaged runtime must be the build of the title's current declaration."""
    import title_selections
    recorded=json.loads((work/profile['application']['receipt']).read_text(encoding='utf-8')).get('selections')
    declared=title_selections.declared(profile)
    generation=title_selections.generation(profile)
    if not isinstance(recorded,dict) or recorded.get('declared')!=declared or recorded.get('generation')!=generation:
        raise ValueError('The title build selections differ from this build; rebuild through the title build entry')
    if recorded.get('overrides'):
        raise ValueError('This build replaced title selections on the build entry; rebuild with the title declaration')
    boot=host['configuration'].get('boot','ipl')
    if boot!=recorded.get('boot','ipl') or (not review and boot!=title_selections.boot_provider(profile)):
        raise ValueError('The runtime boot provider differs from the title declaration')
    effective=title_selections.for_boot(declared,boot)
    honoured=title_selections.verify(effective,host)
    if any(recorded.get('honoured',{}).get(key)!=value for key,value in honoured.items()):
        raise ValueError('The packaged runtime differs from the selections its build honoured')
    for name,wanted in generation.items():
        if recorded.get('honoured',{}).get(name,False)!=wanted:
            raise ValueError('The packaged runtime was not built with the declared '+name)
    return {**title_selections.receipt(declared,recorded['honoured'],generation,host=host),
            'boot':boot,'inactive_ipl':{k:v for k,v in declared.items() if k not in effective}}

def stage_pipeline_cache(title_root,profile,binary,*,runtime_abi=None):
    """Ship the title's declared initial pipeline cache where Aurora and the
    launcher read it, beside the runtime executable. Returns its receipt."""
    declared=profile['application'].get('pipeline_cache')
    manifest=profile['application'].get('pipeline_manifest')
    if not declared and not manifest:return None
    if declared and manifest:raise ValueError('Declare a graphics recipe manifest or a legacy cache, not both')
    if runtime_abi is None:raise ValueError('Rebuild the runtime to record its renderer recipe ABI before packaging recipes')
    abi=pipeline_cache.runtime_recipe_abi(runtime_abi)
    if getattr(release_policy,'PAYLOAD_POLICY_VERSION',0)<4:
        raise ValueError('A bundled pipeline cache requires the shared payload policy that admits it')
    source=(title_root/(manifest or declared)).resolve(strict=True)
    if not source.is_relative_to(title_root.resolve()):raise ValueError('The pipeline cache must be inside the title')
    target=binary/title_runtime.PIPELINE_CACHE_SEED
    if manifest:
        return {'path':'runtime/bin/'+target.name,**pipeline_cache.compile_manifest(source,target,profile,runtime_abi=abi)}
    pipeline_cache.validate_recipe_abi(source,pipeline_cache.read(source),abi)
    shutil.copyfile(source,target)
    return {'path':'runtime/bin/'+target.name,**pipeline_cache.describe(target),'renderer_recipe_abi':abi}

def release_paths(title,work,output,receipt):
    cache=receipt.get('build_cache')
    if not isinstance(cache,str) or not cache or not Path(cache).is_absolute():
        raise ValueError('Rebuild through the title build entry to record its build cache')
    return release_policy.local_paths(
        source_roots=[title.parent,ROOT,shared_tools.ROOT.parent],
        build_roots=[work,output,Path(cache).resolve()])

def write_player_archive(stage,archive,expected,provenance,path_policy):
    # This path is Windows-only. Rename publishes only after the final stage
    # check and refuses to overwrite an existing archive, including a race.
    import tempfile
    sys.path.insert(0,str(ROOT/'external/shared-cores/recomp-platform-core'))
    from recomp_archive import stage_payload, write_entries
    data=stage_payload(stage,files=sorted(expected),hashes=expected,sources=provenance,
                       notices=[name for name in expected if name.startswith('LICENSES/')])
    with tempfile.TemporaryDirectory(dir=archive.parent) as folder:
        candidate=Path(folder)/archive.name
        write_entries(candidate,data,prefix=stage.name)
        if release_policy.payload(stage,path_policy=path_policy)!=expected:
            raise ValueError('Release payload changed during packaging')
        candidate.rename(archive)


def package(title,work,output,*,purpose='release'):
    if getattr(release_policy,'PAYLOAD_POLICY_VERSION',0)<3:
        raise ValueError('Release packaging requires the shared local-path payload policy')
    if os.name!='nt':
        raise ValueError('Player packaging currently supports Windows x64 only; the app-local runtime is not qualified for other platforms')
    title=title.resolve(strict=True);work=work.resolve(strict=True);output=output.resolve()
    profile=json.loads(title.read_text());title_runtime.configure(title)
    receipt=title_runtime.load_receipt(work)
    host=json.loads(Path(receipt['native_host']).read_text())
    configuration=host['configuration']
    path_policy=release_paths(title,work,output,receipt)
    require_player_build(configuration,Path(host['executable']),purpose=purpose)
    selections=declared_selections(profile,work,host,review=purpose=='review')
    # A branch prerelease still requires clean source, the compiled revision,
    # player settings and the ordinary payload/closure checks.
    source_policy='review' if purpose=='prerelease' else purpose
    sources={name:release_policy.source_identity(path,detached=name!='title',purpose=source_policy)
        for name,path in (('title',title.parent),('engine',ROOT),('shared_runtime',shared_tools.ROOT.parent))}
    compiled={}
    import subprocess
    for name,path in (('title',title.parent),('engine',ROOT),('shared_runtime',shared_tools.ROOT.parent)):
        commit=receipt.get('compiled_sources',{}).get(name)
        on_default=bool(commit) and subprocess.run(['git','-C',str(path),'merge-base','--is-ancestor',commit,
            sources[name]['default_revision']],stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL).returncode==0
        if purpose=='prerelease':
            if not commit or commit!=sources[name]['commit']:
                raise ValueError('Prerelease source differs from compiled '+name)
            if name=='title':
                branch=sources[name]['branch']
                if branch=='HEAD' or not subprocess.check_output(
                        ['git','-C',str(path),'ls-remote','origin','refs/heads/'+branch],
                        text=True).startswith(commit+'\t'):
                    raise ValueError('Use the pushed title branch head for a prerelease')
            sources[name].update(purpose=purpose,publishable=True)
        compiled[name]={'commit':commit,'on_default_history':on_default}
    if purpose=='prerelease' and configuration.get('netplay'):
        import re
        pin=re.search(r'GIT_TAG\s+([0-9a-f]{40})',(ROOT/'cmake/RecompNet.cmake').read_text())
        for folder in ('native/app','launcher'):
            dep=work/folder/'_deps/gcnllr_recomp_net-src'
            actual=subprocess.check_output(['git','-C',str(dep),'rev-parse','HEAD'],text=True).strip()
            if not pin or actual!=pin[1] or subprocess.check_output(
                    ['git','-C',str(dep),'status','--porcelain'],text=True):
                raise ValueError('Recomp Net build differs from the declared pin')
        compiled['recomp_net']={'commit':pin[1]}
    provenance_configuration=json.loads(json.dumps(configuration))
    if provenance_configuration.get('function_native_sources'):
        provenance_configuration['function_native_sources'].pop('manifest',None)
    provenance={'purpose':purpose,'publishable':purpose in ('release','prerelease'),
        'compiled':compiled,'packaging_sources':sources,'selections':selections,
        'executable_sha256':host['sha256'],'configuration':provenance_configuration}
    module=Path(receipt['native_module']) if receipt.get('native_module') else None
    closure=workflow.artifact_closure(Path(receipt['native_host']),module)
    stage=output/'stage'/profile['application']['executable']
    if stage.exists():raise ValueError('Preserve existing staging; select a new package output')
    stage.mkdir(parents=True)
    launcher=work/'launcher';suffix='.exe' if os.name=='nt' else ''
    app=launcher/(profile['application']['executable']+suffix)
    if os.name=='nt':bundle_python.verify(launcher/'engine/python')
    shutil.copy2(app,stage/app.name)
    # recomp-image-core disc reader used by Play; disc_import.py expects it beside the launcher.
    reader=launcher/('gcnllr-disc-image'+suffix)
    if not reader.is_file():raise ValueError('Rebuild the launcher: its GameCube disc reader is missing')
    shutil.copy2(reader,stage/reader.name)
    if (launcher/'assets').is_dir():shutil.copytree(launcher/'assets',stage/'assets')
    stage_player.stage(ROOT,shared_tools.ROOT.parent,stage/'engine',handheld=profile.get('build',{}).get('gba_link'),
                       compression=launcher/'engine/tools')
    bundle_python.copy_runtime(launcher/'engine/python',stage/'engine/python')
    shutil.copy2(title,stage/'title.json')
    runtime=stage/'runtime';binary=runtime/'bin';binary.mkdir(parents=True)
    original=Path(closure['executable']['path']);shutil.copy2(original,binary/original.name)
    for name in closure['runtime_libraries']:shutil.copy2(original.parent/name,binary/name)
    host=json.loads(Path(receipt['native_host']).read_text())
    # The launch-only receipt includes no build/source/input paths.
    portable={'executable':'bin/'+original.name,'sha256':closure['executable']['sha256'],
        'runtime_libraries':closure['runtime_libraries'],'configuration':host['configuration'],
        'renderer_recipe_abi':host.get('renderer_recipe_abi'),
        'firmware':{'identity':{'ipl':host['firmware']['identity']['ipl']}}}
    if portable['configuration'].get('function_native_sources'):
        portable['configuration']['function_native_sources']={'sha256':portable['configuration']['function_native_sources']['sha256']}
    write_json(runtime/'host.json',portable)
    flat={'runtime':'recompcore','native_host':'host.json','native_module':None,
          'controller_profiles':receipt.get('controller_profiles',True),'efb_supersampling':receipt.get('efb_supersampling',False)}
    if receipt.get('disc_content'):
        flat['disc_content']=receipt['disc_content']
    if module:
        source=Path(closure['module']['path']);shutil.copy2(source,binary/source.name)
        write_json(runtime/'module.json',{'module':'bin/'+source.name,'sha256':closure['module']['sha256']})
        flat['native_module']='module.json'
    write_json(runtime/profile['application']['receipt'],flat)
    cache=stage_pipeline_cache(title.parent,profile,binary,runtime_abi=host.get('renderer_recipe_abi'))
    if cache:provenance['pipeline_cache']=cache
    prefetch=profile['application'].get('prefetch_plan')
    if prefetch:
        target=stage/prefetch;target.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(title.parent/prefetch,target)
    libraries=[Path(value) for value in os.environ.get('PATH','').split(os.pathsep) if value]
    for file in launcher.glob('*.dll'):shutil.copy2(file,stage/file.name)
    closures={}
    if os.name=='nt':
        # The launcher's compiler runtime comes from its own compiler, not PATH.
        from native_toolchain import cmake_compilers,toolchain_directories
        closures['launcher']=artifact_closure.windows_closure([stage/app.name,stage/reader.name],stage,[launcher,*libraries],'x86_64',
            toolchain=toolchain_directories(cmake_compilers(launcher)))
        closures['runtime']=artifact_closure.windows_closure([binary/original.name],binary,[original.parent,*libraries],'x86_64')
    notices=stage/'LICENSES';notices.mkdir()
    if configuration.get('boot')=='hle':
        shutil.copy2(ROOT/'third_party/droid-gc/font-licenses.txt',notices/'font-licenses.txt')
    if profile['build'].get('gba_link') != host['configuration'].get('gba_link'):
        raise ValueError('Rebuild the title with the declared handheld configuration')
    if profile['build'].get('gba_link'):
        handheld=work/'native/app/handheld-notices'
        shutil.copytree(handheld,notices/'handheld',ignore=shutil.ignore_patterns('src'))
        # Keep the corresponding MPL sources in the release's source tree.
        shutil.copytree(handheld/'src',stage/'source/handheld/src')
    for source,label in ((ROOT,'gcnllr'),(title.parent,'title'),(ROOT/'third_party/lle/runtime','gc-wii-core')):
        for filename in ('LICENSE','LICENSING.md','THIRD_PARTY_NOTICES.md'):
            if (source/filename).is_file():shutil.copy2(source/filename,notices/(label+'-'+filename))
    # Pinned RetroPortingToolKit host cores linked into the launcher/runtime.
    for core in sorted((ROOT/'external/shared-cores').iterdir()):
        for notice in [core/'LICENSE',core/'LICENSE-SCOPE.md',*sorted((core/'LICENSES').glob('*'))]:
            if not notice.is_file():continue
            # Nested notices may have only a project and SPDX identifier
            # for a name. Keep their license context when flattening them.
            prefix='-LICENSE-' if notice.parent.name=='LICENSES' else '-'
            shutil.copy2(notice,notices/(core.name+prefix+notice.name))
    write_json(stage/'PACKAGE-RECEIPT.json',provenance)
    expected=release_policy.payload(stage,path_policy=path_policy)
    archive=output/(profile['application']['executable']+('.review' if purpose=='review' else '')+'.zip')
    if archive.exists():raise ValueError('Preserve the existing archive; choose a new output')
    write_player_archive(stage,archive,expected,provenance,path_policy)
    write_json(archive.with_suffix('.manifest.json'),{'archive':archive.name,'sha256':digest(archive),
        'bytes':archive.stat().st_size,'files':expected,'source_identity':provenance,'dependency_closure':closures})
    return archive
