# SPDX-License-Identifier: MIT
"""Exercise the pinned donor pipeline with tiny, non-executing producer fixtures."""
import contextlib
import importlib.util
import io
import json
import os
from pathlib import Path
import shutil
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import native_build
import native_dol

ROOT=Path(__file__).resolve().parents[1]


class NativeBuildFlow(unittest.TestCase):
    def setUp(self):
        temporary=tempfile.TemporaryDirectory(prefix='native-build-flow-');self.addCleanup(temporary.cleanup)
        self.root=Path(temporary.name);self.out=self.root/'output';self.out.mkdir()
        self.work=self.root/'work';self.disc=self.root/'fixture.iso';self.disc.write_bytes(b'synthetic disc input')
        self.script=self.root/'producer.py';self.script.write_bytes(b'# producer identity fixture; never executed\n')
        self.events=[];self.commands=[];self.reuse=False;self.bad_prepared=False;self.bad_flags=False
        self.track_times=False;self.generated_times={};self.generated_bytes={}
        self.addCleanup(patch.stopall);patch.dict(os.environ,dict(os.environ)).start()
        script=ROOT/'third_party/bluewake/scripts/windows/build.py'
        spec=importlib.util.spec_from_file_location('native_build_donor_fixture',script)
        self.module=importlib.util.module_from_spec(spec);spec.loader.exec_module(self.module)
        patch.object(self.module.subprocess,'run',side_effect=AssertionError('Flow fixtures cannot execute subprocesses')).start()
        patch.object(self.module.subprocess,'check_output',side_effect=AssertionError('Flow fixtures cannot execute subprocesses')).start()
        self.real_main=self.module.main
        case=self

        class Fixture(self.module.Builder):
            # build() and main() remain the real pinned implementation. Only
            # tools/disc/source producers and compiled products are substituted.
            def __init__(self,args):
                self.args=args;self.out=args.out;self.profile=None;self.env=dict(os.environ)
            def check_tools(self):
                case.events.append('tools');self.clang=self.out/'clang.exe';self.clang.write_bytes(b'fixture compiler')
            def dependencies(self):case.events.append('dependencies')
            def disc(self):case.events.append('disc');self.iso=self.args.disc
            def build_dolrecomp(self):
                case.events.append('translator');self.run('dolrecomp-configure',['cmake','fixture'])
                path=self.out/'DolRecomp.exe';path.write_bytes(b'fixture translator');return path
            def configure_app(self):
                case.events.append('configure');self.app_build=self.out/'app';self.app_build.mkdir(exist_ok=True)
                self.run('app-configure',['cmake','fixture'])
            def extract(self,iso,game):
                case.events.append('extract');(game/'rels').mkdir(parents=True)
                (game/'main.dol').write_bytes(b'fixture extracted DOL');(game/'rels/fixture.rel').write_bytes(b'fixture extracted REL')
            def translate(self,dol,out,rels):
                case.events.append('translate');directory=out/'dol/generated/chunks';directory.mkdir(parents=True)
                (directory/'chunk.c').write_bytes(b'void translated(void) {}\n')
            def preparation_receipt(self,sha):
                result={'enabled':bool(self.args.prepared_blocks),'final_digest':sha}
                for name in ('fixed_cpu','fixed_mem1','inline_fp','gather_pipe','direct_calls','inline_gpr',
                             'native_j3d','native_vec','native_math','native_skin','native_game_math','lean_memory',
                             'lean_deadlines','behaviour_timing','lean_blocks','native_entries','cache_ops','native_gx','native_set4'):
                    result[name]=bool(getattr(self.args,name,False))
                if case.bad_flags:result['gather_pipe']=not result['gather_pipe']
                return result
            def generate(self):
                case.events.append('generate');self.run('composite-generate',[sys.executable,case.script])
                source=self.out/'composite-src'
                if case.track_times:
                    self.source_times=case.module.file_times(source)
                    case.module.save_times(self.out/'composite-src.times.json',self.source_times)
                (source/'chunks_dol').mkdir(parents=True,exist_ok=True)
                (source/'generated.h').write_bytes(b'/* generated header fixture */\n')
                (source/'chunks_dol/body.c').write_bytes(b'void body(void) {}\n'+(b'/* prepared */\n' if case.reuse else b''))
                if case.track_times:
                    case.generated_times={p:p.stat().st_mtime_ns for p in source.glob('chunks_dol/*.c')}
                    case.generated_bytes={p:p.read_bytes() for p in case.generated_times}
                sha=native_dol.tree_digest(native_dol.inventory(source))
                for name,value in [('composite-src.digest','raw fixture digest'),('composite-inputs.digest','input fixture digest'),('composite-final.digest',sha)]:
                    (self.out/name).write_bytes((value+'\n').encode())
                self.prepared_current=case.reuse
                if case.reuse:(self.out/'prepared-blocks.json').write_text(json.dumps(self.preparation_receipt(sha)))
            def prepare_blocks(self):
                case.events.append('prepare')
                if self.prepared_current:return
                self.run('prepared-blocks',[sys.executable,case.script])
                body=self.out/'composite-src/chunks_dol/body.c';body.write_bytes(body.read_bytes()+b'/* prepared */\n')
                sha=native_dol.tree_digest(native_dol.inventory(self.out/'composite-src'))
                (self.out/'composite-final.digest').write_bytes((sha+'\n').encode())
                (self.out/'prepared-blocks.json').write_text(json.dumps(self.preparation_receipt('0'*64 if case.bad_prepared else sha)))
            def compile_module(self):
                case.events.append('module');path=self.out/'fixture-module.dll';path.write_bytes(b'fixture module output');return path
            def build_app(self):
                case.events.append('app');path=self.app_build/'BlueWake.exe';path.write_bytes(b'fixture app output');return path
            def package(self,module):
                case.events.append('package');directory=self.out/'BlueWake';directory.mkdir(exist_ok=True)
                shutil.copyfile(module,directory/module.name);shutil.copyfile(self.app_build/'BlueWake.exe',directory/'BlueWake.exe')
                (directory/'BuilderProvenance.json').write_bytes(b'{"fixture":true}\n');return directory
            def run(self,name,command,**kwargs):case.commands.append((name,list(map(str,command))))

        self.fixture=Fixture;self.module.Builder=Fixture

    def run_flow(self,action,after=None):
        args=SimpleNamespace(disc=self.disc,jobs=1,source_only=action=='generate',prepare_only=action=='prepare')
        receipt={'requested_action':action,'disc_sha256':native_build.digest(self.disc),'inputs':{},
            'producers':{'wrapper':native_build.identity(Path(native_build.__file__)),
                         'donor':native_build.identity(Path(self.module.__file__))},'qualification':'unverified'}
        if after:
            def main():self.real_main();after()
            self.module.main=main
        with contextlib.redirect_stdout(io.StringIO()):
            return native_build.run_donor(self.module,args,self.work,self.out,receipt)

    def test_prepare_only_runs_real_source_exit_after_preparation_without_title_products(self):
        receipt=self.run_flow('prepare')
        self.assertEqual(self.events,['tools','dependencies','disc','translator','configure','extract','translate','generate','prepare'])
        self.assertIn('--source-only',receipt['donor_argv']);self.assertIn('--no-mods',receipt['donor_argv'])
        self.assertTrue(receipt['source_completed']);self.assertTrue(receipt['prepared_completed']);self.assertFalse(receipt['build_completed'])
        self.assertEqual(receipt['completed_actions'],{'generate':True,'prepare':True,'module':False,'app':False,'package':False})
        self.assertEqual(set(receipt['outputs']),{'generated_source','prepared_source','prepared_blocks'})
        self.assertEqual(receipt['outputs']['prepared_source']['digest'],json.loads((self.out/'prepared-blocks.json').read_text())['final_digest'])
        self.assertIn(str(self.script),receipt['inputs']['executed_scripts'])
        self.assertIn('-DCMAKE_DISABLE_FIND_PACKAGE_ZLIB=ON',self.commands[0][1])
        self.assertIn('-DBLUEWAKE_RECOMPCORE='+str(self.work/'dependencies/recompcore'),self.commands[1][1])
        self.assertFalse(any(self.out.glob('*.dll')))
        # The actual new consumer accepts this prepared receipt/tree shape;
        # there is still no donor DLL or real title data in this fixture.
        dol=native_dol.prepare(self.out/'composite-src',self.root/'dol-adapted',self.out/'prepared-blocks.json')
        self.assertEqual(len(dol['files']),1)

    def test_source_only_never_claims_a_compiled_build_or_requests_preparation(self):
        (self.out/'gcnllr-build.json').write_text('{"build_completed":true}')
        receipt=self.run_flow('generate')
        self.assertNotIn('prepare',self.events);self.assertFalse(receipt['prepared_completed']);self.assertFalse(receipt['build_completed'])
        self.assertEqual(set(receipt['outputs']),{'generated_source'})
        self.assertEqual(json.loads((self.out/'gcnllr-build.json').read_text())['build_completed'],False)

    def test_reused_prepared_source_is_identified_without_claiming_new_preparation(self):
        self.reuse=True;receipt=self.run_flow('generate')
        self.assertTrue(receipt['outputs']['generated_source']['reused_prepared'])
        self.assertFalse(receipt['prepared_completed']);self.assertNotIn('prepare',self.events)

    def test_prepare_only_can_validate_reused_preparation(self):
        self.reuse=True;receipt=self.run_flow('prepare')
        self.assertTrue(receipt['outputs']['prepared_blocks']['reused'])
        self.assertTrue(receipt['prepared_completed']);self.assertFalse(receipt['build_completed'])

    def prior_prepared_source(self):
        source=self.out/'composite-src';(source/'chunks_dol').mkdir(parents=True)
        body=source/'chunks_dol/body.c';header=source/'generated.h'
        body.write_bytes(b'void body(void) {}\n/* prepared */\n')
        header.write_bytes(b'/* old header: regeneration changes this output */\n')
        old=946684800000000000
        for path in (body,header):os.utime(path,ns=(old,old))
        self.track_times=True
        return body,header,{p:p.stat().st_mtime_ns for p in (body,header)}

    def test_prepare_only_restores_identical_final_body_mtime_but_not_changed_output(self):
        body,header,before=self.prior_prepared_source();original=body.read_bytes()
        receipt=self.run_flow('prepare')
        # The raw body really changed before preparation reconstructed its
        # original final bytes. Exercise the pinned timestamp helper itself.
        self.assertNotEqual(self.generated_bytes[body],original)
        self.assertNotEqual(self.generated_times[body],before[body])
        self.assertEqual(body.read_bytes(),original)
        self.assertEqual(body.stat().st_mtime_ns,before[body])
        self.assertNotEqual(header.stat().st_mtime_ns,before[header])
        self.assertEqual(header.read_bytes(),b'/* generated header fixture */\n')
        self.assertEqual(receipt['outputs']['prepared_mtimes'],{'changed':1,'total':2})
        self.assertFalse((self.out/'composite-src.times.json').exists())
        self.assertTrue(receipt['prepared_completed']);self.assertFalse(receipt['build_completed'])

    def test_source_only_keeps_early_return_and_pending_timestamp_journal(self):
        body,_,before=self.prior_prepared_source();receipt=self.run_flow('generate')
        self.assertNotEqual(body.stat().st_mtime_ns,before[body])
        self.assertEqual(body.read_bytes(),b'void body(void) {}\n')
        self.assertTrue((self.out/'composite-src.times.json').is_file())
        self.assertNotIn('prepared_mtimes',receipt['outputs'])
        self.assertNotIn('prepare',self.events);self.assertFalse(receipt['prepared_completed'])

    def test_failed_preparation_preserves_timestamp_journal_for_retry(self):
        body,_,before=self.prior_prepared_source();self.bad_prepared=True
        with self.assertRaisesRegex(ValueError,'preparation receipt'):self.run_flow('prepare')
        self.assertNotEqual(body.stat().st_mtime_ns,before[body])
        self.assertTrue((self.out/'composite-src.times.json').is_file())
        receipt=json.loads((self.out/'gcnllr-build.json').read_text())
        self.assertNotIn('prepared_mtimes',receipt['outputs']);self.assertEqual(receipt['status'],'failed')

    def test_default_full_pipeline_keeps_compile_app_package_and_actual_output_hashes(self):
        receipt=self.run_flow('build')
        self.assertEqual(self.events[-3:],['module','app','package']);self.assertNotIn('--source-only',receipt['donor_argv'])
        self.assertTrue(receipt['build_completed']);self.assertTrue(all(receipt['completed_actions'].values()))
        for name in ('module','app'):
            item=receipt['outputs'][name];self.assertEqual(item['sha256'],native_build.digest(Path(item['path'])))
        self.assertEqual(set(receipt['outputs']['package']['files']),{'fixture-module.dll','BlueWake.exe','BuilderProvenance.json'})

    def test_wrong_prepared_receipt_stops_before_any_title_compilation(self):
        self.bad_prepared=True
        with self.assertRaisesRegex(ValueError,'preparation receipt'):self.run_flow('prepare')
        receipt=json.loads((self.out/'gcnllr-build.json').read_text())
        self.assertEqual(receipt['status'],'failed');self.assertFalse(receipt['prepared_completed']);self.assertFalse(receipt['build_completed'])
        self.assertNotIn('module',self.events);self.assertIs(self.module.Builder,self.fixture)

    def test_cached_receipt_cannot_relabel_preparation_options_with_a_matching_digest(self):
        self.reuse=True;self.bad_flags=True
        with self.assertRaisesRegex(ValueError,'receipt options'):self.run_flow('prepare')
        receipt=json.loads((self.out/'gcnllr-build.json').read_text())
        self.assertEqual(receipt['status'],'failed');self.assertFalse(receipt['prepared_completed'])

    def test_changed_source_or_executed_producer_cannot_publish_success(self):
        for leaf in ('composite-src/chunks_dol/body.c','../producer.py'):
            with self.subTest(leaf=leaf):
                # Independent output roots keep the actual donor's reuse paths
                # from hiding a new invocation in this mutation test.
                self.out=self.root/('source-case' if leaf.startswith('composite') else 'producer-case');self.out.mkdir()
                target=self.out/leaf
                def mutate():target.write_bytes(target.read_bytes()+b'changed')
                with self.assertRaises(ValueError):self.run_flow('prepare',mutate)
                receipt=json.loads((self.out/'gcnllr-build.json').read_text())
                self.assertEqual(receipt['status'],'failed');self.assertFalse(receipt['build_completed'])

    def test_partial_methods_reject_compile_app_and_package_even_if_called_directly(self):
        for method in ('compile_module','build_app','package'):
            with self.subTest(method=method):
                def main():
                    builder=self.module.Builder(SimpleNamespace(out=self.out))
                    getattr(builder,method)(Path('unused')) if method=='package' else getattr(builder,method)()
                self.module.main=main
                with self.assertRaisesRegex(RuntimeError,'Partial source action'):self.run_flow('prepare')
                self.assertIs(self.module.Builder,self.fixture)

    def test_partial_flags_are_mutually_exclusive_before_any_work(self):
        with patch.object(native_build,'work_root',side_effect=AssertionError('Parsing must reject before work')),\
             contextlib.redirect_stderr(io.StringIO()),self.assertRaises(SystemExit):
            native_build.main(['--disc',str(self.disc),'--out',str(self.out),'--work-root',str(self.work),'--source-only','--prepare-only'])

    def test_wrapper_cli_selects_prepare_action_and_records_real_producer_identities(self):
        expected=json.loads((ROOT/'donors.lock.json').read_text())['bluewake']['commit']
        with patch.object(native_build,'prepare_dependency') as dependency,\
             patch.object(native_build,'environment',return_value={}),\
             patch.object(native_build.subprocess,'check_output',return_value=expected+'\n'),\
             patch.object(native_build,'run_donor') as run:
            native_build.main(['--disc',str(self.disc),'--out',str(self.out),'--work-root',str(self.work),'--prepare-only','--jobs','1'])
        dependency.assert_called_once_with(ROOT, self.work, 'recompcore')
        module,args,work,out,receipt=run.call_args.args
        self.assertTrue(args.prepare_only);self.assertFalse(args.source_only)
        self.assertEqual(receipt['requested_action'],'prepare')
        self.assertEqual(receipt['producers']['donor_builder'],native_build.identity(Path(module.__file__)))
        self.assertEqual(receipt['disc_sha256'],native_build.digest(self.disc))


if __name__=='__main__':unittest.main()
