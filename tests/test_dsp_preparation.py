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
import dsp_prepare as prepare_dsp


class DspPreparation(unittest.TestCase):
    def test_explicit_capture_set_and_new_uploads_cannot_reuse_old_catalog(self):
        with tempfile.TemporaryDirectory() as directory,contextlib.redirect_stdout(io.StringIO()):
            root=Path(directory);bios=root/"bios";first=root/"first";second=root/"second"
            bios.mkdir();first.mkdir();second.mkdir()
            for name,size in (("ipl.bin",32),("dsp_rom.bin",8192),("dsp_coef.bin",4096)):
                (bios/name).write_bytes(bytes(size))
            image=first/"iram-first.bin";image.write_bytes(bytes(8192))
            other=second/"iram-second.bin";other.write_bytes(bytes.fromhex("0004")+bytes(8190))
            with patch.object(prepare_dsp,"generate",wraps=prepare_dsp.generate) as generate:
                catalog=prepare_dsp.prepare(root,bios,captures=first)
                stamp=catalog.parent/"preparation.json"
                prepare_dsp.prepare(root,bios,captures=second)
                self.assertEqual(generate.call_count,2,"An explicit new capture directory was ignored")
                proof=json.loads(stamp.read_text())
                self.assertEqual(Path(proof["captures"]),second.resolve())
                self.assertEqual(set(proof["code_images"]),{other.name})
                # A new upload in the recorded discovery directory also matters
                # when the caller asks to reuse its previous discovery.
                extra=second/"iram-third.bin";extra.write_bytes(bytes.fromhex("0021")+bytes(8190))
                prepare_dsp.prepare(root,bios)
                self.assertEqual(generate.call_count,3,"An additional upload was omitted")
                self.assertEqual(set(json.loads(stamp.read_text())["code_images"]),{other.name,extra.name})
                prepare_dsp.prepare(root,bios,captures=second)
                self.assertEqual(generate.call_count,3)
                # Explicitly narrowing coverage must not retain absent images.
                prepare_dsp.prepare(root,bios,captures=first)
                self.assertEqual(generate.call_count,4)
                self.assertEqual(set(json.loads(stamp.read_text())["code_images"]),{image.name})
                empty=root/"empty";empty.mkdir();before=stamp.read_bytes()
                with self.assertRaisesRegex(ValueError,"No real DSP uploads"):
                    prepare_dsp.prepare(root,bios,captures=empty)
                self.assertEqual(stamp.read_bytes(),before)
                self.assertEqual(generate.call_count,4)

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
