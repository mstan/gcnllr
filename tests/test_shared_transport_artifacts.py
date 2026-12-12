# SPDX-License-Identifier: MIT
"""Wire-policy and native artifact closure qualification with synthetic inputs."""
import json
from pathlib import Path
import socket
import struct
import sys
import tempfile
import threading
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools'))
from debug_transport import JsonLineClient
import artifact_closure as artifacts
import native_toolchain
from workflow_support import DebugClient


class TransportTests(unittest.TestCase):
    def test_ascii_persistent_commands_preserve_policy(self):
        listener = socket.socket()
        listener.bind(('127.0.0.1', 0))
        listener.listen()
        port = listener.getsockname()[1]
        seen = []
        def serve():
            with listener, listener.accept()[0] as connection, connection.makefile('rb') as stream:
                for _ in range(2):
                    seen.append(stream.readline())
                    connection.sendall(b'{"ok":true,"data":"' + b'a' * 4096 + b'"}\n')
        thread = threading.Thread(target=serve)
        thread.start()
        try:
            with JsonLineClient(port, encode=lambda text: text.encode('ascii'),
                                validate=lambda reply, sent: reply, max_response=32 * 1024 * 1024 + 4096) as client:
                self.assertTrue(client.command('status')['ok'])
                self.assertEqual(len(client.command('frame')['data']), 4096)
        finally:
            thread.join()
        self.assertEqual(seen, [b'status\n', b'frame\n'])

    def test_json_ids_increase_on_one_connection(self):
        listener = socket.socket()
        listener.bind(('127.0.0.1', 0))
        listener.listen()
        port = listener.getsockname()[1]
        seen = []
        def serve():
            with listener, listener.accept()[0] as connection, connection.makefile('rb') as stream:
                for _ in range(2):
                    value = json.loads(stream.readline())
                    seen.append(value['id'])
                    connection.sendall(json.dumps({'id': value['id'], 'ok': True}).encode() + b'\n')
        thread = threading.Thread(target=serve)
        thread.start()
        try:
            with DebugClient(port) as client:
                client.command('pause')
                client.command('resume')
        finally:
            thread.join()
        self.assertEqual(seen, [1, 2])

    def test_timeout_discards_ambiguous_connection_without_resend(self):
        listener = socket.socket()
        listener.bind(('127.0.0.1', 0))
        listener.listen()
        port = listener.getsockname()[1]
        release = threading.Event()
        seen = []
        def serve():
            with listener, listener.accept()[0] as connection, connection.makefile('rb') as stream:
                seen.append(stream.readline())
                release.wait()
                seen.append(stream.readline())
        thread = threading.Thread(target=serve)
        thread.start()
        try:
            with JsonLineClient(port, encode=lambda value: value.encode(), validate=lambda reply, sent: reply,
                                max_response=4096, read_timeout=.02) as client:
                with self.assertRaises(TimeoutError):
                    client.command('write 80005000 12345678')
                with self.assertRaises(RuntimeError):
                    client.command('write 80005000 12345678')
        finally:
            release.set()
            thread.join()
        self.assertEqual(seen, [b'write 80005000 12345678\n', b''])


def pe(path, *, imports=False, symbol=b'foo', arch=0x8664, dll=b'service.dll', marker=0):
    data = bytearray(0x800)
    data[:2] = b'MZ'
    struct.pack_into('<I', data, 60, 0x80)
    data[0x80:0x84] = b'PE\0\0'
    struct.pack_into('<HH', data, 0x84, arch, 1)
    struct.pack_into('<H', data, 0x94, 240)
    struct.pack_into('<H', data, 0x98, 0x20b)
    struct.pack_into('<IIII', data, 0x190, 0x600, 0x1000, 0x600, 0x200)
    if imports:
        struct.pack_into('<II', data, 0x110, 0x1100, 40)
        struct.pack_into('<IIIII', data, 0x300, 0x1140, 0, 0, 0x1180, 0x1140)
        struct.pack_into('<Q', data, 0x340, 0x11c0)
        data[0x380:0x380+len(dll)+1] = dll+b'\0'
        data[0x3c2:0x3c2+len(symbol)+1] = symbol+b'\0'
    else:
        struct.pack_into('<II', data, 0x108, 0x1000, 0x80)
        struct.pack_into('<IIIIII', data, 0x210, 1, 1, 1, 0x1080, 0x1088, 0x1090)
        struct.pack_into('<I', data, 0x280, 0x1300)
        struct.pack_into('<I', data, 0x288, 0x10c0)
        data[0x2c0:0x2c0+len(symbol)+1] = symbol+b'\0'
    data[0x7ff] = marker  # distinguishes otherwise identical builds
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(data)
    return path


class ArtifactTests(unittest.TestCase):
    def setUp(self):
        self.temporary = tempfile.TemporaryDirectory()
        self.addCleanup(self.temporary.cleanup)
        self.root = Path(self.temporary.name)

    def test_windows_recursive_imports_architecture_and_export_checks(self):
        exe = pe(self.root/'runtime/game.exe', imports=True)
        dependency = pe(self.root/'sdk/service.dll')
        result = artifacts.windows_closure([exe], exe.parent, [dependency.parent], 'x86_64')
        self.assertEqual(result['modules'], 2)
        self.assertEqual(result['bundled_symbols_checked'], 1)
        self.assertEqual((exe.parent/'service.dll').read_bytes(), dependency.read_bytes())
        with self.assertRaises(artifacts.ReleaseError):
            artifacts.PE(exe, 'arm64')
        pe(exe.parent/'service.dll', symbol=b'bar')
        with self.assertRaisesRegex(artifacts.ReleaseError, 'Missing import'):
            artifacts.windows_closure([exe], exe.parent, [], 'x86_64')

    def test_toolchain_runtime_comes_from_the_building_compiler(self):
        # Git for Windows ships an older libwinpthread-1.dll; an earlier closure
        # resolved through PATH left it beside the executable.
        exe = pe(self.root/'runtime/game.exe', imports=True, dll=b'libwinpthread-1.dll')
        toolchain = pe(self.root/'mingw64/bin/libwinpthread-1.dll', marker=1)
        stale = pe(self.root/'git/mingw64/bin/libwinpthread-1.dll', marker=2)
        (exe.parent/'libwinpthread-1.dll').write_bytes(stale.read_bytes())
        artifacts.windows_closure([exe], exe.parent, [stale.parent, toolchain.parent], 'x86_64',
                                  toolchain=[toolchain.parent])
        self.assertEqual((exe.parent/'libwinpthread-1.dll').read_bytes(), toolchain.read_bytes())
        # Without the toolchain the existing copy wins: the defect this fixes.
        (exe.parent/'libwinpthread-1.dll').write_bytes(stale.read_bytes())
        artifacts.windows_closure([exe], exe.parent, [toolchain.parent], 'x86_64')
        self.assertEqual((exe.parent/'libwinpthread-1.dll').read_bytes(), stale.read_bytes())
        # A case variant of a stale copy is replaced, not kept beside it.
        (exe.parent/'libwinpthread-1.dll').unlink()
        (exe.parent/'LIBWINPTHREAD-1.DLL').write_bytes(stale.read_bytes())
        artifacts.windows_closure([exe], exe.parent, [], 'x86_64', toolchain=[toolchain.parent])
        names = [path.name for path in exe.parent.iterdir() if path.name.lower() == 'libwinpthread-1.dll']
        self.assertEqual(names, ['libwinpthread-1.dll'])
        self.assertEqual((exe.parent/'libwinpthread-1.dll').read_bytes(), toolchain.read_bytes())

    def test_other_libraries_in_a_compiler_directory_keep_declared_order(self):
        exe = pe(self.root/'runtime/game.exe', imports=True)
        declared = pe(self.root/'sdk/service.dll', marker=1)
        pe(self.root/'mingw64/bin/service.dll', marker=2)
        artifacts.windows_closure([exe], exe.parent, [declared.parent], 'x86_64',
                                  toolchain=[self.root/'mingw64/bin'])
        self.assertEqual((exe.parent/'service.dll').read_bytes(), declared.read_bytes())

    def test_runtime_directories_put_the_recorded_compilers_first(self):
        compiler = self.root/'mingw64/bin/gcc.exe'
        compiler.parent.mkdir(parents=True)
        compiler.write_bytes(b'')
        (self.root/'mingw64/bin/g++.exe').write_bytes(b'')
        cache = self.root/'build/CMakeCache.txt'
        cache.parent.mkdir()
        cache.write_text(f'CMAKE_C_COMPILER:FILEPATH={compiler.as_posix()}\n'
                         f'CMAKE_CXX_COMPILER:STRING={(self.root/"mingw64/bin/g++.exe").as_posix()}\n'
                         'CMAKE_BUILD_TYPE:STRING=Release\n', encoding='utf-8')
        compilers = native_toolchain.cmake_compilers(cache.parent)
        self.assertEqual([path.name for path in compilers], ['gcc.exe', 'g++.exe'])
        self.assertEqual(native_toolchain.cmake_compilers(self.root/'missing'), [])
        git = self.root/'git/mingw64/bin'
        git.mkdir(parents=True)
        directories = native_toolchain.runtime_directories(
            {'PATH': str(git), 'ProgramFiles(x86)': str(self.root/'none')}, compilers=compilers)
        self.assertEqual(directories, [compiler.parent.resolve(), git.resolve()])
        self.assertEqual(native_toolchain.toolchain_directories(compilers), [compiler.parent.resolve()])

    def test_truncated_pe_and_missing_dependency_are_errors(self):
        short = self.root/'short.exe'
        short.write_bytes(b'MZ')
        with self.assertRaises(artifacts.ReleaseError):
            artifacts.PE(short, 'x86_64')
        exe = pe(self.root/'game.exe', imports=True)
        with self.assertRaisesRegex(artifacts.ReleaseError, 'missing'):
            artifacts.windows_closure([exe], self.root, [], 'x86_64')

    def test_elf_relocation_policy_is_preserved(self):
        exe = self.root/'bin/game'
        exe.parent.mkdir()
        exe.write_bytes(b'executable')
        library = self.root/'lib'
        library.mkdir()
        source = self.root/'sdk/libgame.so'
        source.parent.mkdir()
        source.write_bytes(b'library')
        calls = []
        def info(path, arch):
            return (['libgame.so', 'libc.so.6'], ['$ORIGIN/../lib']) if path == exe else ([], ['$ORIGIN'])
        with patch.object(artifacts, 'elf_info', side_effect=info), patch.object(artifacts, 'tool', return_value='patchelf'), \
             patch.object(artifacts, 'run', side_effect=lambda argv: calls.append(argv) or ''):
            result = artifacts.linux_closure([exe], library, [source.parent], 'x86_64')
        self.assertEqual(result, {'modules': 2, 'system_dependencies': ['libc.so.6']})
        self.assertIn(['patchelf', '--set-rpath', '$ORIGIN/../lib', str(exe)], calls)
        self.assertIn(['patchelf', '--set-rpath', '$ORIGIN', str(library/'libgame.so')], calls)

    def test_macho_native_host_guard_is_preserved(self):
        with patch.object(artifacts.sys, 'platform', 'win32'), self.assertRaises(artifacts.ReleaseError):
            artifacts.macho_closure([], self.root, [], 'arm64')


if __name__ == '__main__':
    unittest.main()
