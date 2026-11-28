# SPDX-License-Identifier: MIT
"""Use the pinned donor's real builder with all bulk output redirected."""
from __future__ import annotations
import argparse
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import sys
from common import ROOT, digest, environment, work_root, write_json
from native_dol import inventory,tree_digest,producer_identity
import native_dol
from workflow_support import prepare_dependency


def identity(path:Path)->dict:
    return {'path':str(path.resolve()),'sha256':digest(path)}


def source_identity(out:Path)->dict:
    source=out/'composite-src';files=inventory(source)
    result={'path':str(source.resolve()),'files':files,'digest':tree_digest(files)}
    if (out/'composite-final.digest').read_text().strip()!=result['digest']:
        raise ValueError('Composite source differs from its recorded final digest')
    return result


def package_identity(directory:Path)->dict:
    return {'path':str(directory.resolve()),'scope':'Root executables, libraries and builder provenance',
        'files':{p.name:digest(p) for p in sorted(directory.iterdir()) if p.is_file() and
        (p.suffix.lower() in ('.exe','.dll') or p.name=='BuilderProvenance.json')}}


def run_donor(module,args,work:Path,out:Path,receipt:dict)->dict:
    """Use the donor's pipeline; partial actions cannot reach title compilation."""
    upstream=module.Builder;original_argv=sys.argv
    partial=args.source_only or args.prepare_only
    completed={name:False for name in ('generate','prepare','module','app','package')}
    outputs={};inputs=receipt['inputs'];scripts={}
    receipt.update(status='running',completed_actions=completed,outputs=outputs,
                   source_completed=False,prepared_completed=False,build_completed=False)
    receipt_path=out/'gcnllr-build.json'
    write_json(receipt_path,receipt)

    class Builder(upstream):
        def __init__(self,options):
            super().__init__(options)
            self.recompcore=work/'dependencies/recompcore'
            inputs['donor_options']=json.loads(json.dumps(vars(options),default=str))

        def generate(self):
            super().generate()
            outputs['generated_source']=source_identity(out)
            outputs['generated_source']['reused_prepared']=bool(getattr(self,'prepared_current',False))
            inputs['generation_receipts']={name:identity(out/name) for name in
                ('game.json','composite-src.digest','composite-inputs.digest')}
            inputs['translator']=identity(Path(self.dolrecomp))
            inputs['compiler']=identity(Path(self.clang))
            inputs['extracted']={'main.dol':digest(out/'game/main.dol'),
                **{'rels/'+p.name:digest(p) for p in sorted((out/'game/rels').glob('*.rel'))}}
            completed['generate']=True;receipt['source_completed']=True
            if args.prepare_only:
                if self.mods:raise ValueError('Prepare-only requires the unmodified comparison profile')
                self.prepare_blocks()
                # Upstream build() normally restores timestamps after preparing
                # the final source. Its source-only return bypasses that tail.
                if getattr(self,'source_times',None):
                    changed,total=module.keep_unchanged_times(out/'composite-src',self.source_times)
                    (out/'composite-src.times.json').unlink(missing_ok=True)
                    outputs['prepared_mtimes']={'changed':changed,'total':total}
                    print(f'composite source: {changed} of {total} files changed since the last build')

        def prepare_blocks(self):
            reused=bool(getattr(self,'prepared_current',False))
            super().prepare_blocks()
            prepared=out/'prepared-blocks.json'
            producer,prepared_sha=producer_identity(prepared)
            source=source_identity(out)
            if producer.get('final_digest')!=source['digest']:
                raise ValueError('Prepared source differs from its preparation receipt')
            flags={'enabled':bool(self.args.prepared_blocks),**{name:bool(getattr(self.args,name,False)) for name in
                ('fixed_cpu','fixed_mem1','inline_fp','gather_pipe','direct_calls','inline_gpr',
                 'native_j3d','native_vec','native_math','native_skin','native_game_math','lean_memory',
                 'lean_deadlines','behaviour_timing','lean_blocks','native_entries','cache_ops','native_gx','native_set4')}}
            if any(producer.get(name) is not value for name,value in flags.items()):
                raise ValueError('Preparation receipt options differ from the requested donor options')
            outputs['prepared_source']=source
            outputs['prepared_blocks']={'path':str(prepared.resolve()),'sha256':prepared_sha,'reused':reused}
            completed['prepare']=True;receipt['prepared_completed']=True

        def compile_module(self):
            if partial:raise RuntimeError('Partial source action cannot compile the game module')
            result=super().compile_module();outputs['module']=identity(Path(result));completed['module']=True
            return result

        def build_app(self):
            if partial:raise RuntimeError('Partial source action cannot compile the app')
            result=super().build_app();outputs['app']=identity(Path(result));completed['app']=True
            return result

        def package(self,compiled):
            if partial:raise RuntimeError('Partial source action cannot package a title')
            result=Path(super().package(compiled))
            outputs['package']=package_identity(result)
            completed['package']=True
            return result

        def run(self,name,command,**kwargs):
            if name=='dolrecomp-configure':
                command=[*command,'-DCMAKE_DISABLE_FIND_PACKAGE_ZLIB=ON']
            if name=='app-configure':
                command=[*command,f'-DBLUEWAKE_RECOMPCORE={self.recompcore}']
            # Record actual subprocess producers, including preparation scripts.
            for value in command:
                candidate=Path(str(value))
                if candidate.suffix=='.py' and candidate.is_file():
                    path=str(candidate.resolve());sha=digest(candidate)
                    if path in scripts and scripts[path]!=sha:raise ValueError('Executed producer changed between steps')
                    scripts[path]=sha
            return super().run(name,command,**kwargs)

    module.Builder=Builder
    sys.argv=[str(module.__file__),str(args.disc.resolve()),'--out',str(out),
        '--jobs',str(args.jobs),'--no-train','--no-app-pgo','--no-mods','--march','x86-64','--console']
    if partial:sys.argv.append('--source-only')
    receipt['donor_argv']=sys.argv.copy();inputs['executed_scripts']=scripts
    try:
        module.main()
        required=('generate','prepare') if args.prepare_only else (('generate',) if args.source_only else tuple(completed))
        if not all(completed[name] for name in required):raise ValueError('Donor did not complete the requested build stages')
        latest=outputs.get('prepared_source',outputs['generated_source'])
        if source_identity(out)!= {k:v for k,v in latest.items() if k!='reused_prepared'}:
            raise ValueError('Composite source changed after generation/preparation')
        for row in receipt['producers'].values():
            if digest(Path(row['path']))!=row['sha256']:raise ValueError('Source producer changed during the requested action')
        for path,sha in scripts.items():
            if digest(Path(path))!=sha:raise ValueError('Executed producer changed during the requested action')
        if digest(args.disc)!=receipt['disc_sha256']:raise ValueError('Input disc changed during the requested action')
        for name in ('translator','compiler'):
            row=inputs[name]
            if digest(Path(row['path']))!=row['sha256']:raise ValueError('Generation tool changed during the requested action')
        for row in inputs['generation_receipts'].values():
            if digest(Path(row['path']))!=row['sha256']:raise ValueError('Generation input receipt changed during the requested action')
        if inputs['extracted']!={'main.dol':digest(out/'game/main.dol'),
                **{'rels/'+p.name:digest(p) for p in sorted((out/'game/rels').glob('*.rel'))}}:
            raise ValueError('Extracted generation inputs changed during the requested action')
        if completed['prepare']:
            row=outputs['prepared_blocks']
            if digest(Path(row['path']))!=row['sha256']:raise ValueError('Preparation receipt changed during the requested action')
        for name in ('module','app'):
            if completed[name]:
                row=outputs[name]
                if digest(Path(row['path']))!=row['sha256']:raise ValueError('Compiled output changed during the requested action')
        if completed['package'] and package_identity(Path(outputs['package']['path']))!=outputs['package']:
            raise ValueError('Packaged outputs changed during the requested action')
        receipt.update(status='complete',build_completed=not partial,verified_after_action=True)
        write_json(receipt_path,receipt)
        return receipt
    except BaseException as error:
        receipt.update(status='interrupted' if isinstance(error,KeyboardInterrupt) else 'failed',
                       build_completed=False,error=f'{type(error).__name__}: {error}')
        write_json(receipt_path,receipt)
        raise
    finally:
        module.Builder=upstream;sys.argv=original_argv


def main(argv=None) -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--disc", required=True, type=Path)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--work-root", required=True)
    parser.add_argument("--jobs", type=int, default=2)
    action=parser.add_mutually_exclusive_group()
    action.add_argument("--source-only",action="store_true",help="Generate source without requesting optimized preparation or title compilation")
    action.add_argument("--prepare-only",action="store_true",help="Generate and prepare optimized source without compiling or packaging the title")
    args = parser.parse_args(argv)
    work = work_root(args.work_root)
    out = work_root(args.out)
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    os.environ.update(environment(work))
    if os.name == "nt":
        # MSVC ABI builds must not discover MinGW's CRT headers or zlib.
        vs_tools = Path(r"C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake")
        preferred = [Path(r"C:\Program Files\CMake\bin"), vs_tools / "Ninja"]
        inherited = [p for p in os.environ["PATH"].split(os.pathsep) if "msys64" not in p.lower()]
        os.environ["PATH"] = os.pathsep.join([str(p) for p in preferred if p.is_dir()] + inherited)
    donor = ROOT / "third_party/bluewake"
    lock = json.loads((ROOT / "donors.lock.json").read_text())
    expected = lock["bluewake"]["commit"]
    actual = subprocess.check_output(["git", "-C", str(donor), "rev-parse", "HEAD"], text=True).strip()
    if actual != expected:
        raise RuntimeError(f"BlueWake pin mismatch: expected {expected}, got {actual}")
    prepare_dependency(ROOT, work, 'recompcore')
    # No donor-source monkeypatches: subclass its builder at its existing boundary.
    spec = importlib.util.spec_from_file_location("gcnllr_bluewake_builder", donor / "scripts/windows/build.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    receipt={
        'schema':2,'requested_action':'prepare' if args.prepare_only else ('generate' if args.source_only else 'build'),
        "profile": "windwaker-comparison", "bluewake": actual,
        "disc_sha256": digest(args.disc), "interpolation": False,
        "gameplay_mods": False, "native_host_isa": "x86-64",
        "boot_route": "donor-direct-title", "qualification": "unverified",
        'inputs':{'disc':str(args.disc.resolve())},
        'producers':{name:identity(path) for name,path in {
            'wrapper':Path(__file__),'tree_inventory':Path(native_dol.__file__),
            'donor_builder':Path(spec.origin),'donor_manifest':donor/'scripts/ios/composite_manifest.py',
            'donor_profile':donor/'scripts/builder/profiles/bluewake.sh',
            'dependency_lock':donor/'config/dependencies.lock.json','donors_lock':ROOT/'donors.lock.json'}.items()}}
    run_donor(module,args,work,out,receipt)


if __name__ == "__main__":
    main()
