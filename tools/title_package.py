# SPDX-License-Identifier: MIT
"""Stage one title using the engine's launcher and verified runtime closure."""
import json,os,platform,shutil,zipfile
from pathlib import Path
from common import ROOT,digest,write_json
import title_runtime
import workflow_support as workflow
import artifact_closure
import release_policy
import bundle_python
import stage_player,shared_tools

def release_paths(title,work,output,receipt):
    cache=receipt.get('build_cache')
    if not isinstance(cache,str) or not cache or not Path(cache).is_absolute():
        raise ValueError('Rebuild through the title build entry to record its build cache')
    return release_policy.local_paths(
        source_roots=[title.parent,ROOT,shared_tools.ROOT.parent],
        build_roots=[work,output,Path(cache).resolve()])

def package(title,work,output):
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
    if configuration.get('build_type')!='Release' or configuration.get('development') is not False:
        raise ValueError('Release packaging requires a Release player build with development and QA disabled')
    if configuration.get('execution_profile')!='player' or 'qa' in Path(host['executable']).name.lower() or configuration.get('qa_stop_on_miss'):
        raise ValueError('QA runtimes cannot be released')
    release_policy.default_source(title.parent)
    release_policy.default_source(ROOT,detached=True)
    release_policy.default_source(shared_tools.ROOT.parent,detached=True)
    module=Path(receipt['native_module']) if receipt.get('native_module') else None
    closure=workflow.artifact_closure(Path(receipt['native_host']),module)
    stage=output/'stage'/profile['application']['executable']
    if stage.exists():raise ValueError('Preserve existing staging; select a new package output')
    stage.mkdir(parents=True)
    launcher=work/'launcher';suffix='.exe' if os.name=='nt' else ''
    app=launcher/(profile['application']['executable']+suffix)
    if os.name=='nt':bundle_python.verify(launcher/'engine/python')
    shutil.copy2(app,stage/app.name)
    if (launcher/'assets').is_dir():shutil.copytree(launcher/'assets',stage/'assets')
    stage_player.stage(ROOT,shared_tools.ROOT.parent,stage/'engine')
    shutil.copytree(launcher/'engine/python',stage/'engine/python')
    shutil.copy2(title,stage/'title.json')
    runtime=stage/'runtime';binary=runtime/'bin';binary.mkdir(parents=True)
    original=Path(closure['executable']['path']);shutil.copy2(original,binary/original.name)
    for name in closure['runtime_libraries']:shutil.copy2(original.parent/name,binary/name)
    host=json.loads(Path(receipt['native_host']).read_text())
    # The launch-only receipt includes no build/source/input paths.
    portable={'executable':'bin/'+original.name,'sha256':closure['executable']['sha256'],
        'runtime_libraries':closure['runtime_libraries'],'configuration':host['configuration'],
        'firmware':{'identity':{'ipl':host['firmware']['identity']['ipl']}}}
    if portable['configuration'].get('function_native_sources'):
        portable['configuration']['function_native_sources']={'sha256':portable['configuration']['function_native_sources']['sha256']}
    write_json(runtime/'host.json',portable)
    flat={'runtime':'recompcore','native_host':'host.json','native_module':None,
          'controller_profiles':receipt.get('controller_profiles',True),'efb_supersampling':receipt.get('efb_supersampling',False)}
    if module:
        source=Path(closure['module']['path']);shutil.copy2(source,binary/source.name)
        write_json(runtime/'module.json',{'module':'bin/'+source.name,'sha256':closure['module']['sha256']})
        flat['native_module']='module.json'
    write_json(runtime/profile['application']['receipt'],flat)
    prefetch=profile['application'].get('prefetch_plan')
    if prefetch:
        target=stage/prefetch;target.parent.mkdir(parents=True,exist_ok=True);shutil.copy2(title.parent/prefetch,target)
    libraries=[Path(value) for value in os.environ.get('PATH','').split(os.pathsep) if value]
    for file in launcher.glob('*.dll'):shutil.copy2(file,stage/file.name)
    if os.name=='nt':
        artifact_closure.windows_closure([stage/app.name],stage,[launcher,*libraries],'x86_64')
        artifact_closure.windows_closure([binary/original.name],binary,[original.parent,*libraries],'x86_64')
    notices=stage/'LICENSES';notices.mkdir()
    for source,label in ((ROOT,'gcnllr'),(title.parent,'title'),(ROOT/'third_party/lle/runtime','gc-wii-core')):
        for filename in ('LICENSE','LICENSING.md','THIRD_PARTY_NOTICES.md'):
            if (source/filename).is_file():shutil.copy2(source/filename,notices/(label+'-'+filename))
    expected=release_policy.payload(stage,path_policy=path_policy)
    archive=output/(profile['application']['executable']+'.zip')
    if archive.exists():raise ValueError('Preserve the existing archive; choose a new output')
    with zipfile.ZipFile(archive,'x',compression=zipfile.ZIP_DEFLATED) as target:
        for file in stage.rglob('*'):
            if file.is_file():target.write(file,file.relative_to(stage.parent))
    release_policy.verify_zip(archive,stage,expected,path_policy=path_policy)
    return archive
