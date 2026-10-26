# SPDX-License-Identifier: MIT
import hashlib
from pathlib import Path
import tempfile
import unittest
from unittest.mock import patch
import prepare

class Identity(unittest.TestCase):
    def test_pinned_outputs_and_fail_before_mutation(self):
        with tempfile.TemporaryDirectory(prefix='software-gx-identity-') as temp:
            output=Path(temp)/'adapted'
            manifest=prepare.prepare(output)
            stamps={name:Path(row['path']).stat().st_mtime_ns for name,row in manifest['outputs'].items()}
            for row in manifest['outputs'].values():
                self.assertEqual(hashlib.sha256(Path(row['path']).read_bytes()).hexdigest(),row['sha256'])
            prepare.prepare(output)
            self.assertEqual(stamps,{name:Path(row['path']).stat().st_mtime_ns for name,row in manifest['outputs'].items()})
            untouched=Path(temp)/'must-not-exist'
            with patch.dict(prepare.PINS,{'src/gx.c':'0'*64}):
                with self.assertRaisesRegex(ValueError,'Unknown software GX source'):prepare.prepare(untouched)
            self.assertFalse(untouched.exists())

if __name__=='__main__':unittest.main()
