# SPDX-License-Identifier: MIT
"""A stale linker map must not misattribute native CPU samples."""
import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from common import digest
from profile_native import linker_map, verified_receipt


class NativeProfile(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.image = self.root / 'native.dll'
        data = bytearray(1024)
        struct.pack_into('<I', data, 0x3c, 128)
        struct.pack_into('<HHIIIHH', data, 132, 0x8664, 2, 0x12345678, 0, 0, 240, 0)
        struct.pack_into('<Q', data, 176, 0x180000000)
        for i, (rva, flags) in enumerate(((0x1000, 0x60000020), (0x2000, 0x40000040))):
            at = 128 + 24 + 240 + i * 40
            struct.pack_into('<II', data, at + 8, 256, rva)
            struct.pack_into('<I', data, at + 36, flags)
        self.image.write_bytes(data)
        self.map = self.root / 'native.map'
        self.text = (' Timestamp is 12345678\n Preferred load address is 0000000180000000\n'
                     ' 0000:00000000 __AbsoluteZero 0000000000000000 <absolute>\n'
                     ' 0001:00000010 native_body 0000000180001010 body.obj\n'
                     ' 0002:00000020 state_data 0000000180002020 state.obj\n')
        self.map.write_text(self.text)

    def test_executable_rva_only(self):
        self.assertEqual(linker_map(self.map, self.image), [(0x1010, 'native_body')])

    def test_checked_data_rva_for_native_cpu(self):
        self.assertEqual(linker_map(self.map, self.image, False),
                         [(0x1010, 'native_body'), (0x2020, 'state_data')])

    def test_rejects_stale_or_inconsistent_map(self):
        for before, after in (('12345678', '12345679'),
                              ('Preferred load address is 0000000180000000',
                               'Preferred load address is 0000000190000000'),
                              ('0001:00000010', '0003:00000010'),
                              ('0001:00000010', '0001:00000100'),
                              ('0000000180001010', '0000000180001011')):
            with self.subTest(change=after):
                self.map.write_text(self.text.replace(before, after))
                with self.assertRaises(ValueError):
                    linker_map(self.map, self.image)

    def test_rejects_changed_runtime_closure(self):
        dependency = self.root / 'provider.dll'
        dependency.write_bytes(b'checked provider')
        receipt = self.root / 'build.json'
        receipt.write_text(json.dumps(dict(executable=str(self.image), sha256=digest(self.image),
                                          runtime_libraries={dependency.name: digest(dependency)})))
        self.assertEqual(verified_receipt(receipt, 'executable'), self.image)
        dependency.write_bytes(b'other provider')
        with self.assertRaises(ValueError):
            verified_receipt(receipt, 'executable')
        with self.assertRaises(ValueError):
            receipt.write_text(json.dumps(dict(module=str(self.image), sha256='0' * 64)))
            verified_receipt(receipt, 'module')


if __name__ == '__main__':
    unittest.main()
