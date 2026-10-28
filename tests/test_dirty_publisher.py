# SPDX-License-Identifier: MIT
"""Exercise both epoch publishers, including concurrent readers/writers."""
import ctypes
from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]


class DirtyPublisher(unittest.TestCase):
    def test_generations_and_concurrent_observers(self):
        compiler=Path('C:/msys64/mingw64/bin/gcc.exe')
        headers=Path('G:/Temp/Codex/gcnllr/dependencies/recompcore/GXRuntime/include')
        if not compiler.is_file() or not headers.is_dir():
            self.skipTest('Pinned runtime headers and native compiler required')
        env=dict(os.environ,PATH=str(compiler.parent)+os.pathsep+os.environ.get('PATH',''))
        for owner in (0,1):
            with self.subTest(owner=owner),tempfile.TemporaryDirectory(prefix='gcnllr-epoch-') as temporary:
                dll=Path(temporary)/'epoch.dll'
                result=subprocess.run([str(compiler),'-std=c11','-O2','-shared',
                    f'-DGCNLLR_OWNER_MEMORY_PUBLISHER={owner}','-I'+str(headers),
                    str(ROOT/'src/recompcore/guest_memory_dirty.c'),'-o',str(dll)],
                    env=env,text=True,capture_output=True,timeout=30)
                self.assertEqual(result.returncode,0,result.stdout+result.stderr)
                lib=ctypes.CDLL(str(dll))
                try:
                    reset=lib.dol_guest_memory_dirty_reset;reset.argtypes=[];reset.restype=None
                    write=lib.dol_guest_memory_dirty_mark;flush=lib.dol_guest_memory_flush_mark
                    for fn in (write,flush):fn.argtypes=[ctypes.c_uint32]*2;fn.restype=None
                    dirty=lib.dol_guest_memory_dirty_epoch;written=lib.dol_guest_memory_write_epoch
                    for fn in (dirty,written):
                        fn.argtypes=[ctypes.c_uint32,ctypes.c_uint32,ctypes.POINTER(ctypes.c_uint64)]
                        fn.restype=ctypes.c_bool
                    def epoch(fn,a=0,n=4096):
                        value=ctypes.c_uint64();self.assertTrue(fn(a,n,ctypes.byref(value)))
                        return value.value
                    reset();self.assertEqual(epoch(dirty),0)
                    write(0x80000ffe,4)
                    self.assertEqual(epoch(dirty,0,8192),1)
                    self.assertEqual(epoch(written,4096),1)
                    flush(0xc0001000,32)
                    self.assertEqual(epoch(dirty,4096),2)
                    self.assertEqual(epoch(written,4096),1)
                    self.assertEqual(epoch(dirty),1)
                    write(0x01ffffff,2);write(0,0)
                    self.assertEqual(epoch(dirty,4096),2)
                    self.assertFalse(dirty(0x02000000,1,ctypes.byref(ctypes.c_uint64())))
                    self.assertFalse(written(0,1,None))
                    reset()
                    def writer():
                        for _ in range(15000):write(0,4096)
                    def reader():
                        last=0
                        for _ in range(15000):
                            now=epoch(dirty);self.assertGreaterEqual(now,last);last=now
                        return last
                    # The owner provider has one writer and concurrent readers;
                    # the floor additionally supports independent writers.
                    count=1 if owner else 3
                    with ThreadPoolExecutor(max_workers=count+2) as pool:
                        tasks=[pool.submit(writer) for _ in range(count)]+[pool.submit(reader) for _ in range(2)]
                        for task in tasks:task.result()
                    self.assertEqual(epoch(dirty),count*15000)
                    self.assertEqual(epoch(written),count*15000)
                finally:
                    # Release the private DLL before TemporaryDirectory cleanup.
                    import _ctypes
                    _ctypes.FreeLibrary(lib._handle)


if __name__=='__main__':unittest.main()
