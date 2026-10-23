# SPDX-License-Identifier: MIT
"""Verify real GPU output across the display ABI, not merely submitted frames."""
import argparse
import ctypes as c
import _ctypes
import os
from pathlib import Path
import subprocess
import sys
import time
from common import environment, work_root, write_json


class Config(c.Structure):
    _fields_ = [("abi", c.c_uint32), ("title", c.c_char_p), ("data", c.c_char_p),
                ("cache", c.c_char_p), ("hidden", c.c_uint32)]


class Pad(c.Structure):
    _fields_ = [("buttons", c.c_uint32), ("axes", c.c_uint8 * 6)]


class Status(c.Structure):
    _fields_ = [("published", c.c_uint64), ("presented", c.c_uint64), ("coalesced", c.c_uint64),
                ("failed", c.c_uint32), ("quit", c.c_uint32), ("pad", Pad),
                ("readback_ready", c.c_uint32), ("sample_argb", c.c_uint32 * 3)]


START = c.CFUNCTYPE(c.c_int, c.POINTER(Config))
PUBLISH = c.CFUNCTYPE(c.c_int, c.POINTER(c.c_uint8), c.c_uint32, c.c_uint32, c.c_uint32)
STATUS = c.CFUNCTYPE(None, c.POINTER(Status))
STOP = c.CFUNCTYPE(None)


class Api(c.Structure):
    _fields_ = [("abi", c.c_uint32), ("start", START), ("publish", PUBLISH), ("status", STATUS), ("stop", STOP)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work-root", required=True)
    parser.add_argument("--worker", action="store_true", help=argparse.SUPPRESS)
    args = parser.parse_args()
    work = work_root(args.work_root)
    os.environ.update(environment(work))
    if not args.worker:
        # A native startup/shutdown deadlock must fail this bounded diagnostic,
        # not hold the invoking agent or test suite indefinitely.
        try:
            subprocess.run([sys.executable, __file__, "--work-root", str(work), "--worker"],
                           check=True, timeout=90,
                           creationflags=getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0))
        except subprocess.TimeoutExpired as error:
            raise RuntimeError("Aurora GPU/lifecycle check exceeded 90 seconds") from error
        return
    os.environ["SDL_WINDOW_ACTIVATE_WHEN_SHOWN"] = "0"
    base = work / "aurora/build"
    os.add_dll_directory(str(base))
    dll = c.CDLL(str(base / "gcnllr-display.dll"))
    dll.gcnllr_display_get_api.argtypes = [c.c_uint32]
    dll.gcnllr_display_get_api.restype = c.POINTER(Api)
    if dll.gcnllr_display_get_api(999):
        raise RuntimeError("Unknown display ABI was accepted")
    api = dll.gcnllr_display_get_api(2).contents
    data = work / "aurora/contract-test"
    data.mkdir(parents=True, exist_ok=True)
    (data / "result.json").unlink(missing_ok=True)
    cache = work / "aurora/cache"
    cache.mkdir(parents=True, exist_ok=True)
    config = Config(2, b"GameCube display contract", str(data).encode(), str(cache).encode(), 1)
    started = False
    result = None
    try:
        if not api.start(c.byref(config)):
            raise RuntimeError("Aurora display failed to initialize")
        started = True
        width, height = 384, 240
        row = bytes((16,128,16,128)) * 64 + bytes((235,128,235,128)) * 64 + bytes((81,90,81,240)) * 64
        source = (c.c_uint8 * (width * height * 2)).from_buffer_copy(row * height)
        status = Status()
        start = time.monotonic()
        report = start
        while time.monotonic() - start < 45:
            if not api.publish(source, width, height, width * 2):
                raise RuntimeError("Actual field was rejected")
            time.sleep(.05)
            api.status(c.byref(status))
            if time.monotonic() - report >= 5:
                print(f"GPU check: published={status.published}, presented={status.presented}, "
                      f"readback={status.readback_ready}, samples={[hex(v) for v in status.sample_argb]}", flush=True)
                report = time.monotonic()
            if status.failed:
                raise RuntimeError("Aurora failed during native presentation")
            if status.readback_ready and status.presented >= 5:
                actual = list(status.sample_argb)
                expected = (0x000000, 0xFFFFFF, 0xFE0000)
                if all(all(abs(((a >> shift) & 255) - ((e >> shift) & 255)) <= 3
                           for shift in (0,8,16)) for a,e in zip(actual,expected)):
                    result = {"result": "passed", "published": status.published,
                        "presented": status.presented, "gpu_sample_argb": [f"{v:08X}" for v in actual]}
                    break
        if result is None:
            raise RuntimeError("GPU readback did not match input pixels: " + repr([hex(v) for v in status.sample_argb]))
    finally:
        if started:
            api.stop()
            print("Aurora display stopped cleanly", flush=True)
        # Release Aurora's C++ statics while its Dawn/DXC dependencies and the
        # initializing thread's TLS are still alive, before process teardown.
        _ctypes.FreeLibrary(dll._handle)
    write_json(data / "result.json", result)
    print("Aurora display ABI, GPU black/white/red readback and clean unload: PASS", flush=True)


if __name__ == "__main__":
    main()
