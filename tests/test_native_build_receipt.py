# SPDX-License-Identifier: MIT
"""Configured native modules and compilers must match build provenance."""
import sys
import json
import hashlib
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
from reference_build import ReferenceBuild
from native_identity import native_identity


class NativeReceiptTests(unittest.TestCase):
    def test_source_mutation_and_path_escape_are_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            module=Path(directory)
            source=module/'module.c';source.write_bytes(b'/* synthetic source */\n')
            identity={'outputs':{'module.c':hashlib.sha256(source.read_bytes()).hexdigest()}}
            receipt=module/'identity.json';receipt.write_text(json.dumps(identity))
            self.assertEqual(native_identity(module),identity)
            source.write_bytes(b'/* changed without regeneration */\n')
            with self.assertRaisesRegex(ValueError,'differs from its identity'):
                native_identity(module)
            receipt.write_text(json.dumps({'outputs':{'../outside.c':'0'*64}}))
            with self.assertRaisesRegex(ValueError,'inside its module'):
                native_identity(module)
    def test_stale_native_selection_fails_before_build_or_receipt(self):
        for requested,configured in ((None,"module-a"),("module-a",None),("module-a","module-b")):
            with self.subTest(requested=requested,configured=configured), tempfile.TemporaryDirectory() as directory:
                work=Path(directory)
                builder=ReferenceBuild(work,coverage=False,
                    fast_title=work/requested if requested else None)
                builder.build.mkdir(parents=True)
                lines=["GCNLLR_STATIC_CPU:BOOL=ON","GCNLLR_DSP:STRING=LLE"]
                lines += [f"GCNLLR_{group.upper()}:STRING={provider}" for group,provider in builder.services.items()]
                lines += [f"GCNLLR_FAST_TITLE_DIR:PATH={(work/configured).as_posix() if configured else ''}"]
                (builder.build/"CMakeCache.txt").write_text("\n".join(lines)+"\n")
                with patch.object(builder,"command") as command:
                    with self.assertRaisesRegex(ValueError,"native title module"):
                        builder.compile("gcn_boot")
                    command.assert_not_called()
                self.assertFalse(any(builder.base.glob("machine-*.json")))

    def test_stale_compiler_selection_fails_before_build_or_receipt(self):
        for requested,configured in ((None,"clang-a"),("clang-a",None),("clang-a","clang-b")):
            with self.subTest(requested=requested,configured=configured), tempfile.TemporaryDirectory() as directory:
                work=Path(directory)
                builder=ReferenceBuild(work,coverage=False,fast_title=work/"module",
                    fast_clang=work/requested if requested else None)
                builder.build.mkdir(parents=True)
                lines=["GCNLLR_STATIC_CPU:BOOL=ON","GCNLLR_DSP:STRING=LLE"]
                lines += [f"GCNLLR_{group.upper()}:STRING={provider}" for group,provider in builder.services.items()]
                lines += [f"GCNLLR_FAST_TITLE_DIR:PATH={(work/'module').as_posix()}",
                    f"GCNLLR_FAST_TITLE_CLANG:FILEPATH={(work/configured).as_posix() if configured else ''}"]
                (builder.build/"CMakeCache.txt").write_text("\n".join(lines)+"\n")
                with patch.object(builder,"command") as command:
                    with self.assertRaisesRegex(ValueError,"native title compiler"):
                        builder.compile("gcn_boot")
                    command.assert_not_called()
                self.assertFalse(any(builder.base.glob("machine-*.json")))


if __name__=="__main__":unittest.main()
