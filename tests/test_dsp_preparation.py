# SPDX-License-Identifier: MIT
"""A corrupted cached catalog or changed code image must be regenerated."""
import contextlib
import io
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"tools"))
import prepare_dsp


class DspPreparation(unittest.TestCase):
    def test_cache_checks_outputs_and_uploaded_code(self):
        with tempfile.TemporaryDirectory() as directory,contextlib.redirect_stdout(io.StringIO()):
            root=Path(directory);bios=root/"bios";captures=root/"captures"
            bios.mkdir();captures.mkdir()
            (bios/"ipl.bin").write_bytes(b"public synthetic fixture, no execution")
            (bios/"dsp_rom.bin").write_bytes(bytes(8192));(bios/"dsp_coef.bin").write_bytes(bytes(4096))
            image=captures/"iram-fixture.bin";image.write_bytes(bytes(8192))
            with patch.object(prepare_dsp,"generate",wraps=prepare_dsp.generate) as generate:
                catalog=prepare_dsp.prepare(root,bios,captures=captures)
                self.assertEqual(generate.call_count,1)
                prepare_dsp.prepare(root,bios)
                self.assertEqual(generate.call_count,1)
                source=catalog/"bodies_000.cpp";original=source.read_bytes()
                source.write_bytes(b"corrupt cached native code")
                prepare_dsp.prepare(root,bios,captures=captures)
                self.assertEqual(generate.call_count,2)
                self.assertEqual(source.read_bytes(),original)
                before=json.loads((catalog/"identity.json").read_text())["images"]
                image.write_bytes(bytes.fromhex("0004")+bytes(8190))
                prepare_dsp.prepare(root,bios,captures=captures)
                self.assertEqual(generate.call_count,3)
                after=json.loads((catalog/"identity.json").read_text())["images"]
                self.assertNotEqual(before,after)


if __name__=="__main__":unittest.main()
