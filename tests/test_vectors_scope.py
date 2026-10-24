# SPDX-License-Identifier: MIT
"""A parked title capture cannot become a BIOS build input."""
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
import prepare_vectors


class BiosVectorScope(unittest.TestCase):
    def test_old_title_cache_is_not_prepared_or_linked(self):
        with tempfile.TemporaryDirectory() as directory:
            root=Path(directory);old=root/"reference/vectors";old.mkdir(parents=True)
            (old/"title-page.bin").write_bytes(b"parked title capture")
            compiler=root/"compiler";compiler.write_bytes(b"synthetic compiler identity")
            data=bytearray(0x3000);data[0x100:0x104]=bytes.fromhex("4e800020")
            lowmem=root/"lowmem.bin";lowmem.write_bytes(data)
            commands=[]
            def generate(command,**kwargs):
                commands.append(command)
                generated=Path(command[3])/"generated";generated.mkdir(parents=True)
                (generated/"generated.h").write_text("/* public fixture */")
            with patch.object(prepare_vectors,"run",side_effect=generate):
                result=prepare_vectors.prepare(root,compiler,lowmem)
                self.assertEqual(result,root/"reference/vectors-bios")
                self.assertEqual(len(commands),1)
                self.assertNotIn("gcnllr_title_vectors",(result/"vectors.c").read_text())
                self.assertIsNone(json.loads((result/"identity.json").read_text())["title_vectors"])
                prepare_vectors.prepare(root,compiler,lowmem)
                self.assertEqual(len(commands),1)


if __name__=="__main__":unittest.main()
