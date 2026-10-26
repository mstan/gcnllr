# SPDX-License-Identifier: MIT
import copy
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from native_dol import prepare,inventory,tree_digest,verify
import native_dol
import native_rels


class NativeDol(unittest.TestCase):
    def setUp(self):
        self.temporary=tempfile.TemporaryDirectory(prefix='native-dol-source-')
        self.addCleanup(self.temporary.cleanup)
        self.root=Path(self.temporary.name);self.composite=self.root/'composite';self.out=self.root/'adapted'
        self.dol=self.composite/'chunks_dol';self.dol.mkdir(parents=True)
        (self.dol/'changed.c').write_text('void body(CPUState* ctx) {\n    ppc_fallback_instruction(ctx, 0x7C90FBA6u, 0x80001000u);\n    return;\n}\n')
        (self.dol/'unchanged.c').write_bytes(b'void plain(void) {}\r\n')
        (self.composite/'generated.h').write_text('/* private source fixture */\n')
        self.producer=self.root/'prepared-blocks.json'
        self.producer.write_text(json.dumps({'final_digest':tree_digest(inventory(self.composite))}))

    def test_fresh_source_adapter_needs_no_donor_executable_and_preserves_all_originals(self):
        original=(self.dol/'changed.c').read_bytes();unchanged=(self.dol/'unchanged.c').read_bytes()
        receipt=prepare(self.composite,self.out,self.producer)
        self.assertEqual(len(receipt['files']),2)
        self.assertEqual((self.out/'original/changed.c').read_bytes(),original)
        self.assertEqual((self.out/'original/unchanged.c').read_bytes(),unchanged)
        self.assertEqual((self.dol/'unchanged.c').read_bytes(),unchanged)
        self.assertIn('ppc_mtspr(ctx, 1008u', (self.dol/'changed.c').read_text())
        self.assertEqual(receipt['operations'],{'mtspr':1})
        verify(receipt,self.out)
        stamps={p:p.stat().st_mtime_ns for p in [self.dol/'changed.c',self.dol/'unchanged.c',self.out/'module-system.json']}
        self.assertEqual(prepare(self.composite,self.out,self.producer),receipt)
        self.assertEqual(stamps,{p:p.stat().st_mtime_ns for p in stamps})

    def test_mismatched_source_fails_before_mutation(self):
        original=(self.dol/'changed.c').read_bytes();(self.composite/'generated.h').write_text('mutated')
        with self.assertRaisesRegex(ValueError,'producer receipt'):prepare(self.composite,self.out,self.producer)
        self.assertEqual((self.dol/'changed.c').read_bytes(),original);self.assertFalse(self.out.exists())

    def test_changed_unadapted_body_backup_or_producer_is_rejected(self):
        receipt=prepare(self.composite,self.out,self.producer)
        for path in (self.dol/'unchanged.c',self.out/'original/unchanged.c',self.producer):
            with self.subTest(path=path):
                original=path.read_bytes();path.write_bytes(original+b' ')
                try:
                    with self.assertRaises(ValueError):verify(receipt,self.out)
                finally:path.write_bytes(original)
        (self.dol/'extra.c').write_text('void extra(void) {}')
        with self.assertRaisesRegex(ValueError,'source set'):verify(receipt,self.out)

    def test_unexpected_layout_and_output_containment_are_rejected(self):
        (self.composite/'unexpected').mkdir()
        with self.assertRaisesRegex(ValueError,'Unexpected generated'):prepare(self.composite,self.out,self.producer)
        with self.assertRaisesRegex(ValueError,'outside'):prepare(self.composite,self.composite/'inside',self.producer)

    def test_digest_matches_pinned_donor_manifest_not_a_self_generated_oracle(self):
        script=Path(__file__).resolve().parents[1]/'third_party/bluewake/scripts/ios/composite_manifest.py'
        # Mixed case and non-C metadata exercise path ordering and full-tree coverage.
        (self.composite/'Z-metadata.json').write_bytes(b'{}\n')
        (self.composite/'a-header.h').write_bytes(b'/* bytes */\r\n')
        rel=self.composite/'chunks_fixture_1';rel.mkdir();(rel/'body.c').write_bytes(b'void rel(void) {}\n')
        result=subprocess.run([sys.executable,'-B',str(script),str(self.composite)],capture_output=True,text=True,timeout=15,check=True)
        sha,count,units=result.stdout.split()
        files=inventory(self.composite)
        self.assertEqual((count,units),(str(len(files)),'files'))
        self.assertEqual(tree_digest(files),sha)

    def test_idempotent_call_cannot_silently_accept_a_different_composite(self):
        receipt=prepare(self.composite,self.out,self.producer)
        other=self.root/'other';shutil.copytree(self.composite,other)
        with self.assertRaisesRegex(ValueError,'Different generated composite'):
            prepare(other,self.out,self.producer)
        verify(receipt,self.out)

    def test_receipt_cannot_relabel_originals_or_drop_unchanged_dol_provenance(self):
        receipt=prepare(self.composite,self.out,self.producer)
        for mutate in ('manifest','missing','duplicate','counts'):
            changed=copy.deepcopy(receipt)
            if mutate=='manifest':changed['incoming_composite']['generated.h']='0'*64
            elif mutate=='missing':changed['files']=changed['files'][:1]
            elif mutate=='duplicate':changed['files'].append(copy.deepcopy(changed['files'][0]))
            else:changed['operations']={}
            with self.subTest(mutate=mutate),self.assertRaises(ValueError):verify(changed,self.out)
        row=next(v for v in receipt['files'] if v['name']=='unchanged.c')
        for path in [self.dol/row['name'],self.out/'original'/row['name']]:path.write_bytes(path.read_bytes()+b' ')
        row['before']=row['after']=hashlib.sha256((self.dol/row['name']).read_bytes()).hexdigest()
        with self.assertRaisesRegex(ValueError,'incoming producer identity'):verify(receipt,self.out)

    def test_producer_change_is_rejected_even_if_tree_digest_is_the_same(self):
        actual_inventory=inventory;calls=0
        def changed_producer(root):
            nonlocal calls
            result=actual_inventory(root);calls+=1
            if calls==1:self.producer.write_bytes(self.producer.read_bytes()+b' ')
            return result
        before=(self.dol/'changed.c').read_bytes()
        with patch.object(native_dol,'inventory',side_effect=changed_producer):
            with self.assertRaisesRegex(ValueError,'producer receipt changed'):prepare(self.composite,self.out,self.producer)
        self.assertEqual((self.dol/'changed.c').read_bytes(),before)
        self.assertFalse(self.out.exists())

    def test_mutation_during_backup_is_not_overwritten_or_published(self):
        actual_copy=shutil.copyfile;before=(self.dol/'changed.c').read_bytes()
        marker=b'/* concurrent edit */\n'
        def racing_copy(source,dest):
            result=actual_copy(source,dest)
            if Path(source).name=='changed.c':Path(source).write_bytes(before+marker)
            return result
        with patch.object(native_dol.shutil,'copyfile',side_effect=racing_copy):
            with self.assertRaisesRegex(ValueError,'preserving originals'):prepare(self.composite,self.out,self.producer)
        self.assertEqual((self.dol/'changed.c').read_bytes(),before+marker)
        self.assertEqual((self.out/'original/changed.c').read_bytes(),before)
        self.assertFalse((self.out/'module-system.json').exists())

    def test_source_only_rejects_object_inputs_even_when_the_producer_digest_matches(self):
        (self.dol/'body.o').write_bytes(b'not a source body')
        self.producer.write_text(json.dumps({'final_digest':tree_digest(inventory(self.composite))}))
        before=(self.dol/'changed.c').read_bytes()
        with self.assertRaisesRegex(ValueError,'source-only DOL C bodies'):prepare(self.composite,self.out,self.producer)
        self.assertEqual((self.dol/'changed.c').read_bytes(),before);self.assertFalse(self.out.exists())

    def test_fresh_receipt_hands_off_to_normal_rel_preparation(self):
        rel=self.composite/'chunks_fixture_1';rel.mkdir()
        (rel/'body.c').write_bytes(b'void body(CPUState* ctx_param) {}\n')
        (self.composite/'rel_modules.inc').write_text('{1u, 1u, 0xC0400000u, 0x00000004u}\n')
        (self.composite/'module_tables.inc').write_text('static const StaticRecompRange s_chunk_ranges[] = {\n{0x80000000u, 0x80000004u},\n};\n')
        self.producer.write_text(json.dumps({'final_digest':tree_digest(inventory(self.composite))}))
        dol=prepare(self.composite,self.out,self.producer)
        anchor=self.out/'module-system.json';rel_out=self.root/'rel-adapted'
        section=SimpleNamespace(index=1,code=b'\x60\0\0\0',relocations={})
        with patch.object(native_rels,'collect',return_value={'fixture.rel':b'synthetic'}),\
             patch.object(native_rels,'executable_sections',return_value=(1,[section])),\
             patch.object(native_rels,'prepare_memory_ownership',return_value={'fixture':'not a memory test'}):
            receipt=native_rels.prepare(self.composite,self.root/'unused-game-files',rel_out,set(),self.root/'unused-cpu.h',dol_adaptation=anchor)
        self.assertEqual(receipt['dol_adaptation'],{'path':str(anchor.resolve()),'sha256':hashlib.sha256(anchor.read_bytes()).hexdigest()})
        with patch.object(native_rels,'verify_memory_identity'):
            native_rels.verify_prepared(self.composite,rel_out,self.root,receipt)
        # REL preparation changes REL/glue files; the DOL stage still proves
        # all its originals against its immutable incoming producer identity.
        verify(dol,self.out)


if __name__=='__main__':unittest.main()
