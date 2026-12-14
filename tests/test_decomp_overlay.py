# SPDX-License-Identifier: MIT
"""DTK config identity: declared hashes, build.sha1 link outputs and refusals."""
import hashlib
from pathlib import Path
import struct
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import decomp_overlay as overlay

SHA = 'a6782903ef79d4196c8489ecb1b57decb5b3728f'


def write(root, relative, text):
    path = root / relative
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(text, encoding='utf-8')
    return path


class ConfigObjects(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.root = Path(self.temp.name)

    def tearDown(self):
        self.temp.cleanup()

    def config(self, text, sha1=None):
        write(self.root, 'config/V/config.yml', text)
        if sha1 is not None:
            write(self.root, 'config/V/build.sha1', sha1)
        return overlay.config_objects(self.root, 'config/V/config.yml')

    def test_declared_hash_is_used(self):
        rows = self.config('object: sys/main.dol\nhash: ' + SHA +
                           '\nsymbols: config/V/symbols.txt\nsplits: config/V/splits.txt\n')
        self.assertEqual(rows, [{'object': 'sys/main.dol', 'hash': SHA,
                                 'symbols': 'config/V/symbols.txt', 'splits': 'config/V/splits.txt'}])

    def test_link_output_hash_from_build_sha1(self):
        rows = self.config('name: mario\nobject_base: orig/V\nobject: sys/main.dol\n'
                           'symbols: config/V/symbols.txt\nsplits: config/V/splits.txt\n'
                           'block_relocations:\n  - source: 0x8016D818\n',
                           SHA + '  build/V/mario.dol\n')
        self.assertEqual(rows[0]['hash'], SHA)
        self.assertEqual(rows[0]['hash_source'], 'config/V/build.sha1')

    def test_module_output_path(self):
        rel = 'b' * 40
        rows = self.config('name: game\nobject: sys/main.dol\nhash: ' + SHA +
                           '\nsymbols: s\nsplits: p\nmodules:\n- object: files/x.rel\n'
                           '  name: x\n  symbols: xs\n  splits: xp\n',
                           rel + '  build/V/x/x.rel\n')
        self.assertEqual(rows[1]['hash'], rel)

    def test_missing_declarations_are_refused(self):
        body = 'name: mario\nobject: sys/main.dol\nsymbols: s\nsplits: p\n'
        with self.assertRaises(ValueError):
            self.config(body, SHA + '  build/V/other.dol\n')
        with self.assertRaises(ValueError):
            self.config('object: sys/main.dol\nsymbols: s\nsplits: p\n', SHA + '  build/V/mario.dol\n')
        with self.assertRaises(ValueError):
            self.config(body, SHA + '  build/V/mario.dol\n' + SHA + '  build/V/mario.dol\n')
        with self.assertRaises(ValueError):
            self.config(body, 'not a hash  build/V/mario.dol\n')

    def test_original_identity_still_checked(self):
        dol = bytearray(0x100)
        struct.pack_into('>I', dol, 0, 0x100)
        write(self.root, 'config/V/splits.txt', 'Sections:\n\t.text type:code align:4\n')
        write(self.root, 'config/V/symbols.txt', '')
        original = self.root / 'main.dol'
        original.write_bytes(bytes(dol))
        record = {'object': 'sys/main.dol', 'hash': SHA, 'hash_source': 'config/V/build.sha1',
                  'symbols': 'config/V/symbols.txt', 'splits': 'config/V/splits.txt'}
        with self.assertRaises(ValueError):
            overlay.module_overlay(self.root, record, original, rel=False)
        record['hash'] = hashlib.sha1(bytes(dol)).hexdigest()
        write(self.root, 'config/V/build.sha1', record['hash'] + '  build/V/m.dol\n')
        result = overlay.module_overlay(self.root, record, original, rel=False)
        self.assertEqual(result['decomp_sha1_source'], 'config/V/build.sha1')
        self.assertIn('config/V/build.sha1', result['metadata'])


if __name__ == '__main__':
    unittest.main()
