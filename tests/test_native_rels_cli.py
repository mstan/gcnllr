# SPDX-License-Identifier: MIT
"""Real source/receipt/CLI flow over tiny inputs; process boundary is mocked."""
import contextlib
import copy
import io
import json
import os
from pathlib import Path
import shutil
import struct
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import native_dol
import native_rels
from common import ROOT,digest


class NativeRelCli(unittest.TestCase):
    def setUp(self):
        dependency=os.environ.get('GCNLLR_RECOMPCORE')
        if not dependency:self.skipTest('Set GCNLLR_RECOMPCORE for actual pinned memory overlay inputs')
        temporary=tempfile.TemporaryDirectory(prefix='rel-cold-cli-');self.addCleanup(temporary.cleanup)
        self.root=Path(temporary.name);self.work=self.root/'work';self.composite=self.work/'composite-src'
        self.out=self.work/'rel';self.build=self.work/'build';self.game=self.work/'game'
        self.dol_out=self.work/'fresh-dol';self.anchor=self.dol_out/'module-system.json'
        self.producer=self.work/'prepared-blocks.json';self.commands=[];self.mutate=None
        cpu=self.work/'dependencies/recompcore/GXRuntime/include/core/cpu.h'
        cpu.parent.mkdir(parents=True);shutil.copyfile(Path(dependency)/'GXRuntime/include/core/cpu.h',cpu)
        self.addCleanup(patch.stopall)
        patch.object(native_rels,'compiler_environment',return_value={'PATH':'mock toolchain; never executed'}).start()
        patch.object(native_rels.shutil,'which',side_effect=lambda name,**kw:str(self.root/'tools'/(name+'.exe'))).start()
        patch.object(native_rels,'run',side_effect=self.process_boundary).start()

    def create(self,changes=None):
        dol=self.composite/'chunks_dol';dol.mkdir(parents=True)
        (dol/'changed.c').write_text('void body(CPUState* ctx) {\n    ppc_fallback_instruction(ctx, 0x7C90FBA6u, 0x80001000u);\n    return;\n}\n')
        (dol/'unchanged.c').write_bytes(b'void unchanged(void) {}\r\n')
        rel=self.composite/'chunks_fixture_1';rel.mkdir();(rel/'body.c').write_text('void rel_body(CPUState* ctx_param) {\n}\n')
        (self.composite/'generated.h').write_text('/* tiny generated input fixture */\n')
        (self.composite/'module_tables.inc').write_text('static const StaticRecompRange s_chunk_ranges[] = {\n{0x80000000u, 0x80000004u},\n};\n')
        (self.composite/'rel_modules.inc').write_text('{1u, 1u, 0xC0400000u, 0x00000004u}\n')
        options={name:True for name in ('enabled','fixed_cpu','fixed_mem1','inline_fp','gather_pipe','direct_calls',
            'inline_gpr','native_j3d','native_vec','native_math','native_skin','native_game_math',
            'lean_memory','lean_deadlines','behaviour_timing','lean_blocks')}
        options.update(native_entries=False,native_gx=False,native_set4=False)
        if changes:options.update(changes)
        options['final_digest']=native_dol.tree_digest(native_dol.inventory(self.composite))
        self.producer.write_text(json.dumps(options),encoding='utf-8')
        self.dol=native_dol.prepare(self.composite,self.dol_out,self.producer)
        # Independent minimal REL header with one executable NOP section and
        # no imports. Exercise actual collect/executable_sections, no parser mock.
        data=bytearray(0x64)
        for offset,value in ((0,1),(12,2),(16,0x4c),(28,3),(0x54,0x61),(0x58,4),(0x60,0x60000000)):
            struct.pack_into('>I',data,offset,value)
        (self.game/'rels').mkdir(parents=True);(self.game/'rels/fixture.rel').write_bytes(data)
        return options

    def seed_cache(self,changes=None):
        values={'CMAKE_HOME_DIRECTORY':str(ROOT/'third_party/bluewake/cmake/composite'),
            'COMPOSITE_DIR':str(self.composite),'GXRUNTIME_DIR':str(self.work/'dependencies/recompcore/GXRuntime'),
            'ABI_DIR':str(self.work/'dependencies/recompcore/Source/Core/Core/PowerPC/StaticRecomp'),
            'GAME_ID':'GZLE01','CMAKE_GENERATOR':'Ninja','CMAKE_C_FLAGS':'cached flags retained'}
        if changes:values.update(changes)
        self.build.mkdir(exist_ok=True)
        (self.build/'CMakeCache.txt').write_text(''.join(k+':STRING='+v+'\n' for k,v in values.items()),encoding='utf-8')

    def process_boundary(self,command,**kwargs):
        args=list(map(str,command));self.commands.append(args)
        if '-S' in args:
            self.build.mkdir(exist_ok=True)
            values=native_rels.cmake_cache(self.build/'CMakeCache.txt')
            values['CMAKE_HOME_DIRECTORY']=args[args.index('-S')+1]
            values.update(arg[2:].split('=',1) for arg in args if arg.startswith('-D') and '=' in arg)
            (self.build/'CMakeCache.txt').write_text(''.join(k+':STRING='+v+'\n' for k,v in values.items()),encoding='utf-8')
        else:
            self.assertIn('--build',args)
            if self.mutate:self.mutate()
            (self.build/'gGZLE01_recomp.dll').write_bytes(b'mock process product; never executable')

    def cli(self,*options,anchor=True,files=True):
        args=['native_rels.py','--composite',str(self.composite),'--out',str(self.out),'--work-root',str(self.work),'--jobs','1']
        if anchor:args+=['--dol-adaptation',str(self.anchor)]
        if files:args+=['--files',str(self.game)]
        args+=list(options)
        with patch.object(sys,'argv',args),contextlib.redirect_stdout(io.StringIO()):native_rels.main()

    def snapshots(self):
        paths=[p for root in (self.composite,self.out) for p in root.rglob('*') if p.is_file() and
               p.name not in ('built.json','current-rebuild-inputs.json')]
        return {p:(digest(p),p.stat().st_mtime_ns) for p in paths}

    def test_explicit_fresh_receipt_builds_complete_configuration_without_historical_path(self):
        options=self.create({'native_j3d':False})
        with patch.object(native_dol,'verify',wraps=native_dol.verify) as verify:
            self.cli('--build-directory',str(self.build));self.assertGreater(verify.call_count,0)
        built=json.loads((self.out/'built.json').read_text());command=self.commands[0]
        flags={arg[2:].split('=',1)[0]:arg.split('=',1)[1] for arg in command if arg.startswith('-D')}
        expected={'BLUEWAKE_FIXED_CPU':True,'BLUEWAKE_FIXED_MEM1':True,'BLUEWAKE_INLINE_FP':True,
            'BLUEWAKE_GATHER_PIPE':True,'BLUEWAKE_DIRECT_CALLS':True,'BLUEWAKE_NATIVE_J3D':False,
            'BLUEWAKE_NATIVE_VEC':True,'BLUEWAKE_NATIVE_MATH':True,'BLUEWAKE_NATIVE_SKIN':True,
            'BLUEWAKE_NATIVE_GAME_MATH':True,'BLUEWAKE_NATIVE_ENTRIES':False,'BLUEWAKE_NATIVE_GX':False,'BLUEWAKE_NATIVE_SET4':False}
        for name,value in expected.items():self.assertEqual(flags[name],'ON' if value else 'OFF')
        self.assertEqual(flags['GAME_ID'],'GZLE01');self.assertEqual(Path(flags['COMPOSITE_DIR']),self.composite)
        self.assertEqual(Path(flags['GXRUNTIME_DIR']),self.work/'dependencies/recompcore/GXRuntime')
        self.assertEqual(Path(flags['ABI_DIR']),self.work/'dependencies/recompcore/Source/Core/Core/PowerPC/StaticRecomp')
        self.assertEqual(flags['CMAKE_C_COMPILER'],str(self.root/'tools/clang.exe'))
        self.assertEqual(flags['CMAKE_CXX_COMPILER'],str(self.root/'tools/clang++.exe'))
        self.assertIn('-fno-slp-vectorize',flags['CMAKE_C_FLAGS']);self.assertEqual(flags['COMPOSITE_OPTIMIZATION_LEVEL'],'2')
        anchor=native_rels.file_identity(self.anchor)
        self.assertEqual(built['dol_adaptation'],anchor);self.assertEqual(built['prior_dol_adaptation'],anchor['sha256'])
        self.assertEqual(built['configuration']['prepared_blocks'],native_rels.file_identity(self.producer))
        self.assertFalse((self.work/'recompcore-system/module-system042').exists())
        self.assertEqual(built['rel_adaptation']['original_inputs']['fixture.rel'],digest(self.game/'rels/fixture.rel'))

    def test_strict_rebuild_preserves_original_code_receipts_and_source_mtimes(self):
        self.create();self.cli('--build-directory',str(self.build));before=self.snapshots()
        receipt=json.loads((self.out/'native-rels.json').read_text())
        with (patch.object(native_rels,'prepare',side_effect=AssertionError('Do not regenerate prepared bodies')),
              patch.object(native_rels,'refresh_memory',side_effect=AssertionError('Refresh is explicit'))):
            self.cli('--build-only','--build-directory',str(self.build),files=False)
        self.assertEqual(before,self.snapshots())
        self.assertEqual(json.loads((self.out/'native-rels.json').read_text()),receipt)
        self.assertEqual(json.loads((self.out/'built.json').read_text())['rel_adaptation'],receipt)
        self.assertFalse(any(arg.startswith('-DCMAKE_C_FLAGS=') for arg in self.commands[-2]))

    def test_fresh_schema_verifies_unchanged_dol_and_original_producer(self):
        self.create();self.cli();before=(self.out/'native-rels.json').read_bytes()
        paths=[self.composite/'chunks_dol/unchanged.c',self.dol_out/'original/unchanged.c',self.producer]
        for path in paths:
            original=path.read_bytes();path.write_bytes(original+b' ')
            try:
                with self.subTest(path=path),self.assertRaises(ValueError):self.cli('--build-only','--build-directory',str(self.build))
                self.assertEqual((self.out/'native-rels.json').read_bytes(),before);self.assertFalse(self.commands)
            finally:path.write_bytes(original)

    def test_historical_subset_retains_cached_policy_without_claiming_other_dol_provenance(self):
        self.create();fresh=self.anchor;row=next(row for row in self.dol['files'] if row['name']=='changed.c')
        self.anchor=self.work/'legacy/module-system.json';self.anchor.parent.mkdir()
        (self.anchor.parent/'original').mkdir();shutil.copyfile(self.dol_out/'original/changed.c',self.anchor.parent/'original/changed.c')
        self.anchor.write_text(json.dumps({'source':str(self.composite/'chunks_dol'),'files':[row],
            'generator':'historical producer identity retained','system_codegen':'historical system producer'}))
        (self.composite/'chunks_dol/unchanged.c').write_bytes(b'void current_unadapted(void) {}\n')
        self.cli()
        with self.assertRaisesRegex(ValueError,'existing verified CMake cache'):
            self.cli('--build-only','--build-directory',str(self.build))
        self.assertFalse(self.commands)
        self.assertFalse((self.out/'built.json').exists())
        self.seed_cache()
        with patch.object(native_dol,'verify',side_effect=AssertionError('Historical subset is not schema1')):
            self.cli('--build-only','--build-directory',str(self.build))
        built=json.loads((self.out/'built.json').read_text())
        self.assertEqual(built['configuration']['mode'],'historical cached configuration')
        self.assertEqual(built['dol_adaptation'],native_rels.file_identity(self.anchor))
        self.assertFalse(any(arg.startswith('-DBLUEWAKE_') for arg in self.commands[0]))
        self.assertEqual(native_rels.cmake_cache(self.build/'CMakeCache.txt')['CMAKE_C_FLAGS'],'cached flags retained')
        self.assertIn(str(self.composite/'chunks_dol/unchanged.c'),json.loads((self.out/'current-rebuild-inputs.json').read_text())['files'])

    def test_wrong_explicit_anchor_is_rejected_before_refresh_or_receipt_changes(self):
        self.create();self.cli();before=self.snapshots()
        other=self.work/'other.json';shutil.copyfile(self.anchor,other);self.anchor=other
        with (patch.object(native_rels,'refresh_memory',side_effect=AssertionError('Wrong anchor cannot refresh')),
              self.assertRaisesRegex(ValueError,'Explicit DOL adaptation')):
            self.cli('--refresh-memory',files=False)
        self.assertEqual(before,self.snapshots());self.assertFalse(self.commands)

    def test_cache_from_other_source_or_game_is_rejected_before_process_boundary(self):
        self.create();self.cli()
        for changed in ({'COMPOSITE_DIR':str(self.work/'other')},{'GAME_ID':'OTHER1'},{'CMAKE_GENERATOR':'Unix Makefiles'}):
            self.seed_cache(changed)
            with self.subTest(changed=changed),self.assertRaisesRegex(ValueError,'CMake cache'):
                self.cli('--build-only','--build-directory',str(self.build))
            self.assertFalse(self.commands)

    def test_invalid_cli_fails_before_preparation_or_processes(self):
        self.create()
        for options in (('--game-id','bad'),('--jobs','0')):
            with contextlib.redirect_stderr(io.StringIO()),self.assertRaises(SystemExit):self.cli(*options)
        with contextlib.redirect_stderr(io.StringIO()),self.assertRaises(SystemExit):self.cli(anchor=False)
        self.assertFalse(self.out.exists());self.assertFalse(self.commands)

    def test_unknown_dol_schema_is_rejected_before_native_code_changes(self):
        self.create();proof=json.loads(self.anchor.read_text());proof['schema']=99;self.anchor.write_text(json.dumps(proof))
        body=self.composite/'chunks_fixture_1/body.c';before=body.read_bytes()
        with self.assertRaisesRegex(ValueError,'Unknown DOL adaptation'):self.cli()
        self.assertEqual(body.read_bytes(),before);self.assertFalse(self.out.exists())

    def test_fresh_metadata_tampering_is_rejected_before_preparation(self):
        self.create();body=self.composite/'chunks_fixture_1/body.c';before=body.read_bytes()
        (self.composite/'generated.h').write_text('/* changed before REL preparation */\n')
        with self.assertRaisesRegex(ValueError,'Fresh composite provenance'):self.cli()
        self.assertEqual(body.read_bytes(),before);self.assertFalse(self.out.exists())

    def test_fresh_metadata_and_extra_unlisted_code_cannot_become_current_observations(self):
        self.create();self.cli()
        header=self.composite/'module_tables.inc';original=header.read_bytes();header.write_bytes(original+b'/* changed */\n')
        with self.assertRaisesRegex(ValueError,'Fresh composite provenance'):self.cli('--build-only','--build-directory',str(self.build))
        header.write_bytes(original)
        extra=self.composite/'chunks_other_2';extra.mkdir();(extra/'body.c').write_text('void extra(void) {}\n')
        with self.assertRaisesRegex(ValueError,'Fresh composite provenance'):self.cli('--build-only','--build-directory',str(self.build))
        self.assertFalse(self.commands)

    def test_unqualified_native_replay_profile_does_not_reach_cmake(self):
        self.create({'native_gx':True})
        with self.assertRaisesRegex(ValueError,'additional native entry/GX replay'):self.cli('--build-directory',str(self.build))
        self.assertFalse(self.commands)

    def test_nonboolean_prepared_flags_do_not_reach_cmake(self):
        self.create({'native_j3d':1})
        with self.assertRaisesRegex(ValueError,'not boolean'):self.cli('--build-directory',str(self.build))
        self.assertFalse(self.commands)

    def test_fresh_eager_policy_is_immutable_and_rebuild_default_infers_it(self):
        self.create();self.cli('--memory-mode','eager','--build-directory',str(self.build))
        receipt=json.loads((self.out/'native-rels.json').read_text());before=self.snapshots()
        self.assertEqual(receipt['module_memory']['mode'],'eager')
        self.assertEqual(receipt['module_memory']['expected_mode_id'],2)
        self.assertIn('GCNLLR_MEMORY_FIXED=1 GCNLLR_MEMORY_EAGER=1',(self.out/'attach.cmake').read_text())
        self.cli('--build-only','--build-directory',str(self.build),files=False)
        self.assertEqual(before,self.snapshots())
        self.assertEqual(json.loads((self.out/'built.json').read_text())['module_memory'],receipt['module_memory'])
        with self.assertRaisesRegex(ValueError,'immutable preparation'):
            self.cli('--build-only','--memory-mode','guarded')

    def test_eager_cannot_reuse_old_unmarked_cache(self):
        self.create();self.cli('--memory-mode','eager');self.seed_cache()
        with self.assertRaisesRegex(ValueError,'fresh build directory'):
            self.cli('--build-only','--build-directory',str(self.build))
        self.assertFalse(self.commands)

    def test_existing_preparation_requires_explicit_strict_build_only(self):
        self.create();self.cli();before=self.snapshots()
        with self.assertRaisesRegex(ValueError,'immutable'):
            self.cli('--build-directory',str(self.build))
        self.assertEqual(before,self.snapshots());self.assertFalse(self.commands)

    def test_source_mutation_during_mock_build_cannot_publish_built_receipt(self):
        self.create();self.mutate=lambda:(self.composite/'chunks_dol/unchanged.c').write_bytes(b'changed during build')
        with self.assertRaises(ValueError):self.cli('--build-directory',str(self.build))
        self.assertEqual(len(self.commands),2);self.assertFalse((self.out/'built.json').exists())


if __name__=='__main__':unittest.main()
