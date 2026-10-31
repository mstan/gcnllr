# SPDX-License-Identifier: MIT
"""Reject mismatched ownership policies; no native generator/build is exercised."""
import ast
import hashlib
import json
from pathlib import Path
import tempfile
from types import SimpleNamespace
import unittest

ROOT=Path(__file__).resolve().parents[1]
# Load the actual policy functions without initializing the optional donor
# code generator. This is a policy unit, not a simulated cold-build pass.
SOURCE=ROOT/'tools/native_rels.py'
tree=ast.parse(SOURCE.read_text(encoding='utf-8'))
names={'memory_policy','memory_policy_hash','prepared_memory_policy','select_memory_mode','module_attachment','memory_header_contract'}
nodes=[n for n in tree.body if isinstance(n,ast.FunctionDef) and n.name in names]
if {n.name for n in nodes}!=names:raise RuntimeError('Memory policy functions changed; update the explicit unit boundary')
constants=[ast.literal_eval(n.value) for n in tree.body if isinstance(n,ast.Assign) and
           any(isinstance(t,ast.Name) and t.id=='MEMORY_MODE_HEADER_CONTRACT' for t in n.targets)]
if len(constants)!=1:raise RuntimeError('Missing unique memory header contract')
namespace={'ROOT':ROOT,'Path':Path,'hashlib':hashlib,'json':json,'MEMORY_MODE_HEADER_CONTRACT':constants[0]}
exec(compile(ast.Module(body=nodes,type_ignores=[]),str(SOURCE),'exec'),namespace)
native_rels=SimpleNamespace(**namespace)


class MemoryBuildContract(unittest.TestCase):
    def fixture(self,temporary,mode):
        directory=Path(temporary)
        policy=native_rels.memory_policy(mode)
        (directory/'attach.cmake').write_text(native_rels.module_attachment(directory,policy),encoding='utf-8')
        return directory,{'module_memory':policy}

    def test_rebuild_cannot_reselect_bytes_as_guarded(self):
        with tempfile.TemporaryDirectory(prefix='gcnllr-memory-policy-') as temporary:
            directory,receipt=self.fixture(temporary,'bytes')
            self.assertEqual(native_rels.select_memory_mode(receipt,None,directory),'bytes')
            with self.assertRaisesRegex(ValueError,'immutable'):
                native_rels.select_memory_mode(receipt,'guarded',directory)

    def test_byte_receipt_cannot_build_with_disabled_index(self):
        with tempfile.TemporaryDirectory(prefix='gcnllr-memory-policy-') as temporary:
            directory,receipt=self.fixture(temporary,'bytes')
            path=directory/'attach.cmake';path.write_text(path.read_text().replace('GCNLLR_MEMORY_BYTES=1','GCNLLR_MEMORY_BYTES=0'))
            with self.assertRaisesRegex(ValueError,'does not match'):
                native_rels.prepared_memory_policy(receipt,directory)

    def test_guarded_floor_does_not_silently_enable_bytes(self):
        with tempfile.TemporaryDirectory(prefix='gcnllr-memory-policy-') as temporary:
            directory,receipt=self.fixture(temporary,'guarded')
            path=directory/'attach.cmake';path.write_text(path.read_text().replace('GCNLLR_MEMORY_BYTES=0','GCNLLR_MEMORY_BYTES=1'))
            with self.assertRaisesRegex(ValueError,'does not match'):
                native_rels.prepared_memory_policy(receipt,directory)

    def test_private_preview_label_is_not_a_normal_build_mode(self):
        with self.assertRaises(ValueError):native_rels.memory_policy('bytes-preview')

    def test_policy_attests_the_actual_compiled_header(self):
        actual=native_rels.memory_header_contract(ROOT/'include/gcnllr/memory_access.h')
        self.assertEqual(native_rels.MEMORY_MODE_HEADER_CONTRACT,actual)


if __name__=='__main__':unittest.main()
