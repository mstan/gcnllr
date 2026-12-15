# SPDX-License-Identifier: MIT
"""Exercise Windows hidden player builds through local launcher pipes, without ICE.

Build endpoint.c as a shared library using the pinned recomp-net include/ and
src/ directories and link librecomp_net.a, ws2_32, iphlpapi, bcrypt, shell32.
Example: python run.py --endpoint PATH --title PATH --work PATH --disc PATH
--bios PATH --output NEW_DIR --script INPUTS --players 4 --start 6000
Use a title-specific test-input script to reach gameplay before --start (wire
input ticks). A portrait command can document the scene. Keep data private.
"""
import _winapi
import argparse
import collections
import ctypes as c
import os
from pathlib import Path
import random
import re
import subprocess as sp
import sys
import threading
import time

import psutil

def check(ok, reason):
    if not ok:
        raise RuntimeError(reason)


class Hub(threading.Thread):
    def __init__(self, args):
        super().__init__()
        self.args = args
        self.stopping = threading.Event()
        self.failure = None
        self.session = random.randrange(1, 2**31)
        self.pipes = []
        self.removed = set()
        self.tips = [c.c_uint() for _ in range(args.players)]
        self.totals = [0] * args.players
        self.peak_delay_queue = 0
        dll = self.dll = c.CDLL(str(args.endpoint.resolve()))
        ptr, num, raw = c.c_void_p, c.c_uint, c.c_char_p
        dll.endpoint.argtypes = [ptr, ptr]
        dll.endpoint.restype = ptr
        dll.finish.argtypes = [ptr]
        dll.finish.restype = None
        dll.receive_from.argtypes = [ptr, raw, c.POINTER(num), num, num]
        dll.send_packet_to.argtypes = [ptr, raw, num]
        dll.lost.argtypes = [ptr, num]
        dll.leave.argtypes = [ptr, num, num]
        dll.peak.argtypes = [ptr, num]

    def connect(self):
        child_read, parent_write = _winapi.CreatePipe(None, 1 << 20)
        parent_read, child_write = _winapi.CreatePipe(None, 1 << 20)
        pipe = self.dll.endpoint(parent_read, parent_write)
        if not pipe:
            for h in (parent_read, parent_write, child_read, child_write):
                _winapi.CloseHandle(h)
            raise RuntimeError("cannot open test endpoint")
        self.pipes.append(pipe)
        return [child_read, child_write]

    def ticks(self):
        return [t.value for t in self.tips]

    def run(self):
        try:
            # Two FIFO paths per peer. Guest-to-guest traverses both legs.
            rng = random.Random(344)
            delay = self.args.latency / 1000
            q = [collections.deque(), collections.deque()]
            buf = c.create_string_buffer(1200)
            dll = self.dll
            while not self.stopping.is_set():
                for i, pipe in enumerate(self.pipes):
                    if i in self.removed:
                        continue
                    for _ in range(128):
                        n = dll.receive_from(pipe, buf, c.byref(self.tips[i]), i, self.session)
                        if n <= 0:
                            check(n != -2, f"invalid packet from seat {i}")
                            if n < 0:
                                self.removed.add(i)
                            break
                        self.totals[i] += 1
                        packet = buf[:n]
                        now = time.perf_counter()
                        for j in range(len(self.pipes)):
                            if j != i and j not in self.removed and rng.random() >= self.args.loss:
                                extra = int(bool(i and j))
                                q[extra].append((now + delay * (1 + extra), j, packet))
                now = time.perf_counter()
                for path in q:
                    self.peak_delay_queue = max(self.peak_delay_queue, len(path))
                    check(len(path) < 65536, "synthetic delay queue overflow")
                    while path and path[0][0] <= now:
                        _, j, packet = path.popleft()
                        if j not in self.removed:
                            if dll.send_packet_to(self.pipes[j], packet, len(packet)) < 0:
                                self.removed.add(j)
                time.sleep(.001)
        except BaseException as err:
            self.failure = err

    def stop(self):
        self.stopping.set()
        if self.ident:
            self.join()

    def close(self):
        self.stop()
        print("bridge peaks (in,out)", [(self.dll.peak(p,0), self.dll.peak(p,1)) for p in self.pipes])
        for p in self.pipes:
            self.dll.finish(p)


def play(args, hub, seat):
    title = args.title.resolve()
    runner = title.parent / "gcnllr/tools/title.py"
    profile = args.output.resolve() / str(seat)
    profile.mkdir()
    env = dict(os.environ, SDL_AUDIO_DRIVER="dummy")
    if args.script:
        env["GCNLLR_TEST_INPUT_SCRIPT"] = str(args.script.resolve(strict=True))
    handles = hub.connect()
    try:
        for h in handles:
            os.set_handle_inheritable(h, True)
        info = sp.STARTUPINFO()
        info.lpAttributeList = {"handle_list": handles}
        command = [sys.executable, "-B", runner, "--title", title, "play",
                   "--profile", profile, "--work-root", args.work.resolve(),
                   "--background", "--bios", args.bios.resolve(), "--disc", args.disc.resolve(),
                   "--netplay", str(hub.session), str(seat), str(args.delay),
                   "0123"[:args.players], "-", "-", "--netplay-pipe", *map(str, handles)]
        with (profile / "runner.log").open("wb") as f:
            return psutil.Popen(command, close_fds=True, startupinfo=info, cwd=profile, env=env,
                                creationflags=sp.CREATE_NO_WINDOW, stdout=f, stderr=sp.STDOUT)
    finally:
        for h in handles:
            _winapi.CloseHandle(h)


def main_thread(game):
    # Toolhelp order isn't guaranteed. Match creation time to the process.
    k = c.WinDLL("kernel32", use_last_error=True)
    k.OpenThread.argtypes = [c.c_uint, c.c_int, c.c_uint]
    k.OpenThread.restype = c.c_void_p
    k.CloseHandle.argtypes = [c.c_void_p]
    k.GetThreadTimes.argtypes = [c.c_void_p] + [c.POINTER(c.c_ulonglong)] * 4
    candidates = []
    for t in game.threads():
        handle = k.OpenThread(0x800, False, t.id)
        if not handle:
            continue
        try:
            times = [c.c_ulonglong() for _ in range(4)]
            if k.GetThreadTimes(handle, *map(c.byref, times)):
                candidates.append((times[0].value, t.id, t.user_time + t.system_time))
        finally:
            k.CloseHandle(handle)
    candidates.sort()
    born, tid, cpu = candidates[0]
    check(born < candidates[1][0] and cpu > 0 and
          abs(born / 1e7 - 11644473600 - game.create_time()) < .25,
          "could not identify the active primary thread")
    print("simulation thread", tid, "cpu seconds", round(cpu, 2))
    return k, tid


def pause(game, thread, mode, seconds, hub):
    before = hub.ticks()
    total = hub.totals[-1]
    if mode == "process":
        game.suspend()
        try:
            time.sleep(seconds)
            held = hub.ticks()
        finally:
            game.resume()
    else:
        k, tid = thread
        h = k.OpenThread(2, False, tid)
        check(h, "OpenThread failed")
        try:
            previous = k.SuspendThread(c.c_void_p(h))
            check(previous != -1, "SuspendThread failed")
            try:
                check(previous == 0, "already suspended")
                time.sleep(seconds)
                held = hub.ticks()
            finally:
                check(k.ResumeThread(c.c_void_p(h)) == 1, "ResumeThread failed")
        finally:
            k.CloseHandle(h)
    print(mode, seconds, before, "->", held, "packets while held", hub.totals[-1]-total)
    check(held[-1] - before[-1] <= 2, "selected thread did not stop input progression")
    return held


def read_log(args, seat):
    f = next((args.output / str(seat) / "sessions").glob("play-*/run.log"))
    return f.read_text(errors="replace")


def run(args):
    args.output.mkdir(parents=True, exist_ok=False)
    count = 1 if args.case == "startup" else args.players
    hub = Hub(args)
    runners = []
    games = []
    print(args.output, args.case, count, "one-way ms", args.latency, "loss", args.loss)

    def healthy():
        if hub.failure:
            raise hub.failure
        check(not hub.removed and all(p.poll() is None for p in runners),
              f"unexpected departure at {hub.ticks()} (inspect profiles)")

    def sample():
        a = hub.ticks()
        start = time.perf_counter()
        time.sleep(3)
        healthy()
        b = hub.ticks()
        elapsed = time.perf_counter() - start
        rates = [round((y-x)/elapsed, 1) for x,y in zip(a,b)]
        print("ticks", b, "per second", rates, "spread", max(b)-min(b))
        check(max(b)-min(b) <= args.delay+2, "peers failed to converge")
        return min(rates)

    try:
        for i in range(count):
            runners.append(play(args, hub, i))
        hub.start()
        if args.case == "startup":
            rc = runners[0].wait()
            log = read_log(args, 0)
            reports = log.count("waiting for startup phase=")
            check(rc and reports >= 23 and "startup agreement timed out after 120 seconds" in log,
                  f"missing watchdog evidence ({reports} status lines, exit {rc})")
            print("startup watchdog verified", reports, "reports")
            return
        next_progress = 0
        while min(hub.ticks()) < args.start:
            healthy()
            if min(hub.ticks()) >= next_progress:
                print("waiting for scene", hub.ticks())
                next_progress += 1500
            time.sleep(.1)
        for p in runners:
            game, = [child for child in p.children(recursive=True)
                     if child.name().lower() == "gcnllr-native-reset.exe"]
            check(all(flag in game.cmdline() for flag in ("--hidden","--mute")), "visible player")
            games.append(game)
        check(all("transport=launcher ICE relay, threaded" in read_log(args,i)
                  for i in range(count)), "wrong transport")
        baseline = sample()
        check(baseline >= args.min_rate, "insufficient baseline")
        if args.case == "drop":
            # A dead guest cannot send BYE. Mimic the host's link callback.
            hub.stop()
            began = time.perf_counter()
            games[-1].kill()
            # Surviving guests only receive the relayed BYE. The host alone
            # receives the link callback from its own local bridge.
            for p in hub.pipes[1:-1]:
                check(hub.dll.leave(p,count-1,hub.session) > 0, "departure relay failed")
            check(hub.dll.lost(hub.pipes[0], count-1) == 0, "link notification failed")
            for p in runners:
                p.wait()
            elapsed = time.perf_counter() - began
            for i in range(count-1):
                reason = (f"peer left the match (player {count})" if i else
                          f"peer disconnected (player {count}, link failed)")
                check(reason in read_log(args,i),
                      "missing seat information")
            print("named guest loss", round(elapsed,3), "seconds including shutdown")
            check(elapsed < 15, "late failure notification")
            return
        thread = main_thread(games[-1])
        cases = [("simulation", .3), ("simulation", 5), ("simulation", 30), ("process", 5)]
        if args.case != "stalls":
            cases = [item for item in cases if item[0] == args.case]
        for repeat in range(args.repeats):
            for mode, seconds in cases:
                healthy()
                held = pause(games[-1], thread, mode, seconds, hub)
                begin = time.perf_counter()
                while any(t <= prev for t, prev in zip(hub.ticks(), held)):
                    healthy()
                    time.sleep(.005)
                print("trial", repeat+1, "all advancing after ms",
                      round((time.perf_counter()-begin)*1000))
                check(sample() >= max(args.min_rate, .75*baseline), "slow recovery")
        healthy()
        hub.stop()
        for i,p in enumerate(hub.pipes):
            check(hub.dll.leave(p,(i+1)%count,hub.session) > 0, "cannot end match")
        for p in runners:
            p.wait()
        for i,p in enumerate(runners):
            log = read_log(args,i)
            match = re.search(r"pipe closed peak in=(\d+) out=(\d+) error=(\d+)",log)
            check(match and match[3] == "0" and "peer left the match" in log and
                  not re.search(r"peer disconnected|pipe (read|write) failed|input disagreement|"
                                r"match connection failed|queue overflow|incompatible Recomp Net",log),
                  f"seat {i} failed")
            print("seat", i, match[0], "exit", p.returncode)
            check(p.returncode == 0, "bad player exit")
            if args.case == "simulation":
                check(int(match[1]) < 1024, "simulation pause exceeded the inbound target")
        print("completed", args.repeats, "rounds")
    finally:
        hub.close()
        for p in runners:
            if p.poll() is None:
                for child in p.children(recursive=True):
                    try:
                        child.kill()
                    except psutil.NoSuchProcess:
                        pass
                p.kill()
                p.wait()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("title","work","bios","disc","output","endpoint"):
        parser.add_argument("--"+name, type=Path, required=True)
    parser.add_argument("--script", type=Path)
    parser.add_argument("--players", type=int, choices=(2,3,4), default=2)
    parser.add_argument("--delay", type=int, choices=range(2,21), default=6)
    parser.add_argument("--latency", type=float, default=15)
    parser.add_argument("--loss", type=float, default=0)
    parser.add_argument("--start", type=int, default=6000)
    parser.add_argument("--min-rate", type=float, default=30)
    parser.add_argument("--repeats", type=int, default=5)
    parser.add_argument("--case", choices=("startup","drop","stalls","simulation","process"), default="stalls")
    options = parser.parse_args()
    if (options.latency < 0 or not 0 <= options.loss < 1 or options.repeats < 1
            or options.start < 1 or options.min_rate <= 0):
        parser.error("invalid workload")
    run(options)
