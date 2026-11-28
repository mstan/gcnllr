# SPDX-License-Identifier: MIT
"""Preparation contracts without game data or desktop interaction."""
import hashlib
import json
from pathlib import Path
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
import workflow_support as tool


def put(path, data):
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return path


def document(path, value):
    return put(path, json.dumps(value).encode())


class WorkflowTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name).resolve()

    def reply(self, payload, *, fragmented=False):
        listener = socket.socket()
        listener.bind(('127.0.0.1', 0))
        listener.listen()
        port = listener.getsockname()[1]
        def serve():
            try:
                with listener, listener.accept()[0] as client:
                    request = b''
                    while not request.endswith(b'\n'):
                        request += client.recv(4096)
                    self.assertEqual(json.loads(request), {'id': 1, 'cmd': 'execution_state'})
                    for chunk in ([payload[i:i+3] for i in range(0, len(payload), 3)] if fragmented else [payload]):
                        client.sendall(chunk)
            except (BrokenPipeError, ConnectionResetError):
                pass
        thread = threading.Thread(target=serve)
        thread.start()
        try:
            return tool.request(port, 'execution_state')
        finally:
            thread.join()

    def test_fragmented_reply(self):
        self.assertTrue(self.reply(b'{"id":1,"ok":true,"paused":true}\n', fragmented=True)['paused'])

    def test_malformed_eof_wrong_id_error_and_size(self):
        for payload in (b'', b'{"id":1,"ok":true}', b'{}\n', b'[]\n', b'{"id":true,"ok":true}\n',
                        b'{"id":2,"ok":true}\n', b'{"id":1,"ok":false,"error":"failed"}\n',
                        b'{"id":1,"ok":1}\n', b'not-json\n', b'x' * (8 * 1024 * 1024) + b'\n'):
            with self.subTest(payload=payload[:64]), self.assertRaises((RuntimeError, ValueError)):
                self.reply(payload)
        with self.assertRaises(ValueError):
            tool.request(1, 'ignored', id=9)

    def artifacts(self):
        exe = put(self.root/'bin/host.exe', b'host')
        module = put(self.root/'bin/module.dll', b'module')
        library = put(self.root/'bin/service.dll', b'service')
        host = {'executable': str(exe), 'sha256': tool.digest(exe),
                'runtime_libraries': {library.name: tool.digest(library)},
                'firmware': {'identity': {'ipl': hashlib.sha256(b'ipl').hexdigest()}},
                'configuration': {'title_cpu': 'module', 'firmware_cpu': 'module'}}
        host_path = document(self.root/'host.json', host)
        module_path = document(self.root/'module.json', {'module': str(module), 'sha256': tool.digest(module)})
        return host_path, module_path, host

    def test_closure_mutation_and_library_names(self):
        host_path, module_path, host = self.artifacts()
        closure = tool.artifact_closure(host_path, module_path)
        self.assertEqual(closure['executable']['sha256'], host['sha256'])
        for name in ('../other.dll', 'a/b.dll', 'a\\b.dll', '..', 'C:stream'):
            document(host_path, {**host, 'runtime_libraries': {name: 'bad'}})
            with self.assertRaises(ValueError):
                tool.artifact_closure(host_path, module_path)
        document(host_path, host)
        for path in (self.root/'bin/host.exe', self.root/'bin/module.dll', self.root/'bin/service.dll'):
            original = path.read_bytes()
            path.write_bytes(b'changed')
            with self.assertRaises(ValueError):
                tool.artifact_closure(host_path, module_path)
            path.write_bytes(original)

    def test_runtime_bios_and_required_module(self):
        host, module, _ = self.artifacts()
        bios = self.root/'bios'
        for name, data in (('ipl.bin', b'ipl'), ('dsp_rom.bin', b'rom'), ('dsp_coef.bin', b'coef')):
            put(bios/name, data)
        disc = put(self.root/'disc.iso', b'disc')
        self.assertEqual(tool.runtime_closure(host, module, bios, disc)['disc'], tool.identity(disc))
        with self.assertRaises(ValueError):
            tool.runtime_closure(host, None, bios, disc)
        (bios/'ipl.bin').write_bytes(b'different')
        with self.assertRaises(ValueError):
            tool.runtime_closure(host, module, bios, disc)

    def test_session_preserves_source_and_progress(self):
        source = put(self.root/'fixture.raw', b'original-card')
        prepared = tool.prepare_session(self.root/'work', 'owner', card_fixture=source)
        self.assertEqual(prepared['card'].read_bytes(), source.read_bytes())
        prepared['card'].write_bytes(b'new-progress')
        tool.prepare_session(self.root/'work', 'owner', card_fixture=source)
        self.assertEqual(prepared['card'].read_bytes(), b'new-progress')
        self.assertEqual(source.read_bytes(), b'original-card')
        for name in ('', '.', '..', '../outside', 'a/b', 'a\\b', 'C:other'):
            with self.assertRaises(ValueError):
                tool.prepare_session(self.root, name)
        with self.assertRaises(FileExistsError):
            tool.prepare_session(self.root/'work', 'owner', fresh=True)

    def test_failed_card_seed_never_publishes_partial_progress(self):
        source = put(self.root/'fixture.raw', b'original-card')
        work = self.root/'work'
        def partial_copy(input_file, output):
            output.write(b'partial')
            raise OSError('injected failed copy')
        with patch.object(tool.shutil, 'copyfileobj', side_effect=partial_copy), self.assertRaises(OSError):
            tool.prepare_session(work, 'test', card_fixture=source)
        session = work/'sessions/test'
        self.assertEqual(list(session.glob('MemoryCardA.raw*')), [])
        result = tool.prepare_session(work, 'test', card_fixture=source)
        self.assertEqual(result['card'].read_bytes(), b'original-card')

    def test_source_change_or_concurrent_card_never_replaces_progress(self):
        source = put(self.root/'fixture.raw', b'original-card')
        work = self.root/'work'
        copy = tool.shutil.copyfileobj
        def changed_source(input_file, output):
            copy(input_file, output)
            source.write_bytes(b'changed-source')
        with patch.object(tool.shutil, 'copyfileobj', side_effect=changed_source), self.assertRaises(ValueError):
            tool.prepare_session(work, 'changed', card_fixture=source)
        self.assertEqual(list((work/'sessions/changed').glob('MemoryCardA.raw*')), [])
        def concurrent_card(input_file, output):
            copy(input_file, output)
            put(work/'sessions/concurrent/MemoryCardA.raw', b'other-progress')
        with patch.object(tool.shutil, 'copyfileobj', side_effect=concurrent_card), self.assertRaises(ValueError):
            tool.prepare_session(work, 'concurrent', card_fixture=source)
        self.assertEqual((work/'sessions/concurrent/MemoryCardA.raw').read_bytes(), b'other-progress')
        self.assertEqual(list((work/'sessions/concurrent').glob('*.pending-*')), [])

    def disc(self):
        data = bytearray(0x5000)
        data[:8] = b'TEST01\0\0'
        data[0x1c:0x20] = bytes.fromhex('c2339f3d')
        struct.pack_into('>I', data, 0x420, 0x3000)
        struct.pack_into('>I', data, 0x3000, 0x100)
        struct.pack_into('>I', data, 0x3090, 4)
        data[0x3100:0x3104] = b'DOL!'
        struct.pack_into('>3I', data, 0x2450, 0x81200000, 4, 0)
        data[0x2460:0x2464] = b'APP!'
        path = put(self.root/'original.iso', data)
        profile = {'disc_id': 'TEST01', 'revision': 0, 'disc_size': len(data),
                   'disc_sha256': tool.digest(path),
                   'dol_sha256': hashlib.sha256(data[0x3000:0x3104]).hexdigest(),
                   'apploader_sha256': hashlib.sha256(data[0x2440:0x2464]).hexdigest()}
        return path, profile

    def test_disc_extraction_is_deterministic_and_read_only(self):
        path, profile = self.disc()
        original = path.read_bytes()
        prepared = tool.read_original_disc(path, profile)
        first = tool.write_original_regions(prepared, self.root/'extracted')
        self.assertEqual(first, tool.write_original_regions(prepared, self.root/'extracted'))
        self.assertEqual(path.read_bytes(), original)
        (self.root/'extracted/main.dol').write_bytes(b'other')
        with self.assertRaises(FileExistsError):
            tool.write_original_regions(prepared, self.root/'extracted')

    def test_disc_layout_and_identity_reject_bad_inputs(self):
        path, profile = self.disc()
        original = path.read_bytes()
        changes = [(0, b'OTHER!'), (0x1c, b'bad!'), (0x420, struct.pack('>I', 0xfffffffc)),
                   (0x3000, struct.pack('>I', 0xfffffff0)), (0x3090, struct.pack('>I', 0xffffffff)),
                   (0x2450, struct.pack('>I', 0x80000000)), (0x2454, struct.pack('>I', 0xffffffff)),
                   (0x3100, b'bad!'), (0x2460, b'bad!'), (0x4000, b'mod!')]
        for start, payload in changes:
            data = bytearray(original)
            data[start:start+len(payload)] = payload
            path.write_bytes(data)
            with self.subTest(start=start), self.assertRaises(ValueError):
                tool.read_original_disc(path, profile)
        path.write_bytes(original[:0x100])
        with self.assertRaises(ValueError):
            tool.read_original_disc(path, profile)

    def git(self, root, *args):
        return subprocess.check_output(['git', '-C', str(root), *args], text=True, stderr=subprocess.STDOUT).strip()

    def commit(self, root):
        self.git(root, 'add', '.')
        self.git(root, '-c', 'user.name=Fixture', '-c', 'user.email=fixture@example.invalid', 'commit', '-qm', 'fixture')
        return self.git(root, 'rev-parse', 'HEAD')

    def test_dependency_exact_acquisition_offline_wrong_and_dirty(self):
        source = self.root/'source'
        source.mkdir()
        self.git(source, 'init')
        put(source/'data', b'locked')
        pin = self.commit(source)
        engine = self.root/'engine'
        donor = engine/'third_party/bluewake'
        donor.mkdir(parents=True)
        self.git(donor, 'init')
        document(donor/'config/dependencies.lock.json', {'dependencies': [
            {'id': 'recompcore', 'sha': pin, 'url': source.as_uri()}]})
        document(engine/'donors.lock.json', {'bluewake': {'commit': self.commit(donor)}})
        work = self.root/'work'
        with self.assertRaises(FileNotFoundError):
            tool.prepare_dependency(engine, work, 'recompcore', acquire=False)
        dependency = tool.prepare_dependency(engine, work, 'recompcore')
        self.assertEqual(self.git(dependency, 'rev-parse', 'HEAD'), pin)
        self.assertEqual(tool.prepare_dependency(engine, work, 'recompcore', acquire=False), dependency)
        put(dependency/'untracked', b'dirty')
        with self.assertRaises(ValueError):
            tool.prepare_dependency(engine, work, 'recompcore')
        (dependency/'untracked').unlink()
        put(dependency/'data', b'changed')
        with self.assertRaises(ValueError):
            tool.prepare_dependency(engine, work, 'recompcore')
        self.commit(dependency)
        with self.assertRaises(ValueError):
            tool.prepare_dependency(engine, work, 'recompcore')
        with self.assertRaises(ValueError):
            tool.prepare_dependency(engine, work, '../escape')


if __name__ == '__main__':
    unittest.main()
