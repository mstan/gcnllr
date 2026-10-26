# SPDX-License-Identifier: MIT
"""Refresh real pinned memory overlays without relabeling prepared CPU code."""
import copy
import hashlib
import json
import os
from pathlib import Path
import shutil
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import native_memory_ownership
import native_rels

ROOT=Path(__file__).resolve().parents[1]


class NativeRelMemoryRefresh(unittest.TestCase):
    def setUp(self):
        dependency=os.environ.get('GCNLLR_RECOMPCORE')
        if not dependency:self.skipTest('Set GCNLLR_RECOMPCORE for actual pinned overlay refresh fixtures')
        self.temporary=tempfile.TemporaryDirectory(prefix='native-memory-refresh-')
        self.addCleanup(self.temporary.cleanup)
        self.root=Path(self.temporary.name)/'repo';self.work=Path(self.temporary.name)/'work'
        self.composite=self.work/'composite';self.out=self.work/'rel';self.out.mkdir(parents=True)
        self.donor=self.root/'third_party/bluewake/cmake/composite'
        for name in ('gather_pipe.h','inline_gpr.h','module_export.c'):
            self.put(self.donor/name,(ROOT/'third_party/bluewake/cmake/composite'/name).read_bytes())
        for name in ('include/gcnllr/memory_access.h','src/recompcore/memory_access.c',
                     'include/gcnllr/native_rel.h','tools/native_memory_ownership.py'):
            self.put(self.root/name,(ROOT/name).read_bytes())
        self.addCleanup(patch.stopall)
        patch.object(native_rels,'ROOT',self.root).start()
        patch.object(native_memory_ownership,'__file__',str(self.root/'tools/native_memory_ownership.py')).start()
        cpu=Path(dependency)/'GXRuntime/include/core/cpu.h'
        memory=native_memory_ownership.prepare(cpu,self.donor,self.out/'memory')
        self.rel=self.composite/'chunks_fixture_1/body.c';self.put(self.rel,b'void fixture(void) {}\n')
        self.rel_backup=self.out/'original/chunks_fixture_1/body.c';self.put(self.rel_backup,b'original REL fixture\n')
        self.dol=self.composite/'chunks_dol/adapted.c';self.put(self.dol,b'void adapted(void) {}\n')
        self.unadapted=self.composite/'chunks_dol/unadapted.c';self.put(self.unadapted,b'void donor(void) {}\n')
        self.dol_receipt=self.work/'recompcore-system/module-system042/module-system.json'
        self.dol_backup=self.dol_receipt.parent/'original/adapted.c';self.put(self.dol_backup,b'original DOL fixture\n')
        self.json(self.dol_receipt,{'source':str(self.composite/'chunks_dol'),'generator':'b'*64,
            'system_codegen':'c'*64,'files':[{'name':'adapted.c','before':self.sha(self.dol_backup),'after':self.sha(self.dol)}]})
        self.body_header=self.composite/'gcnllr_relocated.h';self.put(self.body_header,b'/* prepared body contract */\n')
        for name in ('module_export.c','attach.cmake','rel_catalog.inc'):
            self.put(self.out/name,b'/* prepared glue */\n')
        self.put(self.out/'attach.cmake',native_rels.module_attachment(self.out,native_rels.memory_policy('guarded')).encode())
        self.receipt={'module_memory':native_rels.memory_policy('guarded'),'generator':'a'*64,'original_inputs':{'fixture.rel':'d'*64},'sections':1,
            'files':[{'path':'chunks_fixture_1/body.c','before':self.sha(self.rel_backup),
                      'after':self.sha(self.rel),'relocated_sites':1}],
            'module_export_original':self.sha(self.donor/'module_export.c'),
            'outputs':{name:self.sha(self.out/name) for name in ('module_export.c','attach.cmake','rel_catalog.inc')},
            'body_header':self.sha(self.body_header),'memory_ownership':memory}
        self.json(self.out/'native-rels.json',self.receipt)
        self.json(self.out/'built.json',{'rel_adaptation':copy.deepcopy(self.receipt),
            'prior_dol_adaptation':self.sha(self.dol_receipt)})

    @staticmethod
    def put(path,data):
        path.parent.mkdir(parents=True,exist_ok=True);path.write_bytes(data)

    @classmethod
    def json(cls,path,value):cls.put(path,(json.dumps(value,indent=2)+'\n').encode())

    @staticmethod
    def sha(path):return hashlib.sha256(path.read_bytes()).hexdigest()

    def change_predicate(self):
        path=self.root/'include/gcnllr/memory_access.h'
        text=path.read_text(encoding='utf-8')
        self.assertEqual(text.count('if(!size)return false;'),1)
        self.put(path,text.replace('if(!size)return false;','if(!size)return false; /* compatible implementation edit */').encode())

    def refresh(self):return native_rels.refresh_memory(self.composite,self.out,self.work)

    def test_actual_producer_refresh_is_idempotent_and_preserves_original_provenance(self):
        native_rels.verify_prepared(self.composite,self.out,self.work,self.receipt)
        self.change_predicate()
        with self.assertRaises(ValueError):native_rels.verify_prepared(self.composite,self.out,self.work,self.receipt)
        code_before={p:self.sha(p) for p in (self.rel,self.rel_backup,self.dol,self.dol_backup,self.body_header,self.out/'module_export.c')}
        with patch.object(native_rels,'prepare_memory_ownership',wraps=native_memory_ownership.prepare) as producer:
            refreshed=self.refresh();self.assertEqual(producer.call_count,2)
        self.assertEqual(native_rels.code_identity(refreshed),native_rels.code_identity(self.receipt))
        self.assertEqual(refreshed['generator'],'a'*64)
        self.assertNotEqual(refreshed['memory_ownership']['adapter']['header'],self.receipt['memory_ownership']['adapter']['header'])
        self.assertEqual(refreshed['memory_ownership']['outputs'],self.receipt['memory_ownership']['outputs'])
        self.assertEqual(code_before,{p:self.sha(p) for p in code_before})
        baseline=Path(refreshed['memory_refresh']['code_receipt']['path'])
        self.assertEqual(json.loads(baseline.read_text()),self.receipt)
        tracked={p:(self.sha(p),p.stat().st_mtime_ns) for p in self.out.rglob('*') if p.is_file()}
        self.assertEqual(self.refresh(),refreshed)
        self.assertEqual(tracked,{p:(self.sha(p),p.stat().st_mtime_ns) for p in tracked})
        native_rels.verify_prepared(self.composite,self.out,self.work,refreshed)

    def test_explicit_cli_refresh_needs_no_original_game_files_or_body_generation(self):
        self.change_predicate()
        argv=['native_rels.py','--composite',str(self.composite),'--out',str(self.out),
              '--work-root',str(self.work),'--refresh-memory']
        with patch.object(sys,'argv',argv),patch.object(native_rels,'prepare',side_effect=AssertionError('native regeneration')):
            native_rels.main()
        refreshed=json.loads((self.out/'native-rels.json').read_text())
        self.assertEqual(refreshed['generator'],self.receipt['generator'])
        self.assertIn('memory_refresh',refreshed)

    def test_orchestrator_only_change_requires_explicit_refresh_without_rewriting_code(self):
        # A CLI/build-orchestration edit is a new rebuild producer, not a new
        # identity for guest code generated by the original adapter.
        producer=self.root/'tools/native_rels.py'
        self.put(producer,Path(native_rels.__file__).read_bytes())
        with patch.object(native_rels,'__file__',str(producer)):
            refreshed=self.refresh()
            tracked=(self.rel,self.rel_backup,self.dol,self.dol_backup,self.unadapted,
                     self.body_header,self.out/'module_export.c',self.out/'attach.cmake',
                     self.out/'rel_catalog.inc')
            before={p:(self.sha(p),p.stat().st_mtime_ns) for p in tracked}
            self.put(producer,producer.read_bytes()+b'\n# Changed CLI fixture; code adaptation is unchanged.\n')
            with self.assertRaisesRegex(ValueError,'Prepared input changed'):
                native_rels.verify_prepared(self.composite,self.out,self.work,refreshed)
            with patch.object(native_rels,'prepare_memory_ownership',wraps=native_memory_ownership.prepare) as actual:
                updated=self.refresh()
                self.assertEqual(actual.call_count,2)
            self.assertEqual(updated['memory_refresh']['producer']['sha256'],self.sha(producer))
            self.assertEqual(native_rels.code_identity(updated),native_rels.code_identity(refreshed))
            self.assertEqual(before,{p:(self.sha(p),p.stat().st_mtime_ns) for p in tracked})
            native_rels.verify_prepared(self.composite,self.out,self.work,updated)

    def test_legacy_shape_cannot_refresh_to_new_semantic_header_without_fresh_policy(self):
        # Synthetic historical receipt shape with otherwise valid identities:
        # absence of the fresh immutable policy must retain the OLD contract.
        legacy=copy.deepcopy(self.receipt);del legacy['module_memory']
        self.json(self.out/'native-rels.json',legacy)
        self.json(self.out/'built.json',{'rel_adaptation':copy.deepcopy(legacy),
            'prior_dol_adaptation':self.sha(self.dol_receipt)})
        before=(self.out/'native-rels.json').read_bytes()
        with patch.object(native_rels,'prepare_memory_ownership') as producer:
            with self.assertRaisesRegex(ValueError,'outside its pending predicate'):self.refresh()
        producer.assert_not_called();self.assertEqual(before,(self.out/'native-rels.json').read_bytes())

    def test_rejects_unrelated_tampering_before_touching_overlay(self):
        self.change_predicate()
        targets=(self.rel,self.rel_backup,self.dol,self.dol_backup,self.body_header,self.out/'module_export.c',
                 self.out/'attach.cmake',self.donor/'module_export.c',self.dol_receipt,
                 Path(self.receipt['memory_ownership']['outputs']['gather_pipe.h']['path']),
                 self.root/'src/recompcore/memory_access.c',self.root/'tools/native_memory_ownership.py',
                 Path(self.receipt['memory_ownership']['manifest']))
        for target in targets:
            with self.subTest(path=target):
                original=target.read_bytes();receipt=(self.out/'native-rels.json').read_bytes()
                self.put(target,original+b'\n/* unrelated mutation */\n')
                try:
                    with self.assertRaises((ValueError,json.JSONDecodeError)):self.refresh()
                    self.assertEqual((self.out/'native-rels.json').read_bytes(),receipt)
                    self.assertFalse((self.out/'memory-refresh-baseline').exists())
                finally:self.put(target,original)
        extra=self.rel.parent/'extra.c';self.put(extra,b'void extra(void) {}\n')
        with self.assertRaisesRegex(ValueError,'source set changed'):self.refresh()

    def test_rejects_header_interface_and_unknown_overlay_shape(self):
        header=self.root/'include/gcnllr/memory_access.h';original=header.read_bytes()
        self.put(header,original.replace(b'GCN_NATIVE_MEMORY_PAGE_SHIFT 12u',b'GCN_NATIVE_MEMORY_PAGE_SHIFT 13u'))
        with self.assertRaisesRegex(ValueError,'interface changed'):self.refresh()
        self.put(header,original.replace(b'pending_range(uint32_t offset,uint32_t size)',
                                         b'pending_range(uint32_t offset,uint64_t size)'))
        with self.assertRaisesRegex(ValueError,'interface changed'):self.refresh()
        self.put(header,original);self.change_predicate()
        def wrong_output(*args):
            result=native_memory_ownership.prepare(*args)
            row=result['outputs']['gather_pipe.h'];path=Path(row['path'])
            self.put(path,path.read_bytes()+b'\n/* unknown generated shape */\n');row['sha256']=self.sha(path)
            return result
        with patch.object(native_rels,'prepare_memory_ownership',side_effect=wrong_output):
            with self.assertRaisesRegex(ValueError,'overlay body changed'):self.refresh()
        self.assertFalse((self.out/'memory-refresh-baseline').exists())

    def test_cannot_refresh_relabelled_adapter_source(self):
        self.change_predicate()
        receipt=copy.deepcopy(self.receipt)
        source=self.root/'src/recompcore/memory_access.c';self.put(source,source.read_bytes()+b'\n/* unrelated */\n')
        receipt['memory_ownership']['adapter']['source']['sha256']=self.sha(source)
        self.json(Path(receipt['memory_ownership']['manifest']),receipt['memory_ownership'])
        self.json(self.out/'native-rels.json',receipt)
        with self.assertRaisesRegex(ValueError,'immutable original overlay identities'):self.refresh()

    def test_refresh_baseline_cannot_be_relabelled(self):
        self.change_predicate();refreshed=self.refresh()
        baseline=Path(refreshed['memory_refresh']['code_receipt']['path'])
        self.put(baseline,baseline.read_bytes()+b'\n')
        with self.assertRaisesRegex(ValueError,'Prepared input changed'):self.refresh()

    def test_current_inventory_observes_unadapted_code_without_relabelling_it(self):
        observed=native_rels.current_rebuild_inputs(self.composite,self.out,self.work,self.receipt)
        self.assertIn(str(self.unadapted.resolve()),observed['files'])
        self.assertIn('not original',observed['scope'])
        self.put(self.unadapted,b'void changed(void) {}\n')
        self.assertNotEqual(observed,native_rels.current_rebuild_inputs(self.composite,self.out,self.work,self.receipt))
        self.assertEqual(self.receipt['generator'],'a'*64)

    def test_build_only_detects_input_mutation_during_mock_build(self):
        build=self.work/'build';build.mkdir()
        # Historical receipts can only reuse their verified configuration.
        cache={'CMAKE_HOME_DIRECTORY':self.donor,'COMPOSITE_DIR':self.composite,
               'GXRUNTIME_DIR':self.work/'dependencies/recompcore/GXRuntime',
               'ABI_DIR':self.work/'dependencies/recompcore/Source/Core/Core/PowerPC/StaticRecomp',
               'GAME_ID':'GZLE01','CMAKE_GENERATOR':'Ninja'}
        self.put(build/'CMakeCache.txt',''.join(f'{key}:STRING={value}\n' for key,value in cache.items()).encode())
        argv=['native_rels.py','--composite',str(self.composite),'--files',str(self.work),
              '--out',str(self.out),'--work-root',str(self.work),'--build-only','--build-directory',str(build),'--jobs','1']
        count=0
        def fake_run(*args,**kwargs):
            nonlocal count
            count+=1
            if count==2:self.put(self.unadapted,b'void mutation_during_build(void) {}\n')
        before=(self.out/'built.json').read_bytes()
        with patch.object(sys,'argv',argv),patch.object(native_rels,'compiler_environment',return_value={'PATH':os.environ['PATH']}),patch.object(native_rels,'run',side_effect=fake_run):
            with self.assertRaisesRegex(ValueError,'compilation inputs changed'):native_rels.main()
        self.assertEqual(count,2);self.assertEqual((self.out/'built.json').read_bytes(),before)


if __name__=='__main__':unittest.main()
