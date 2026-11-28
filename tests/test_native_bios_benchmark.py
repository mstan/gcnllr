# SPDX-License-Identifier: MIT
"""Exercise the benchmark protocol with a fake host, never a game or real card."""
import argparse
import io
import itertools
import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import check_native_bios
from common import digest


class FakeHost:
    def __init__(self, native_miss=False):
        self.field=0;self.returncode=None;self.pid=1234;self.command=None
        self.native_miss=native_miss;self.queries=[]

    def __call__(self, command, **kwargs):
        self.command=command
        self.environment=kwargs['env']
        return self

    def poll(self):return self.returncode
    def wait(self,timeout=None):
        if timeout is not None:raise AssertionError('Host-time kill cutoff is forbidden')
        self.returncode=0;return 0
    def terminate(self):self.returncode=-1
    def __enter__(self):return self
    def __exit__(self,*args):pass
    def makefile(self,*args):return self
    def settimeout(self,*args):pass
    def flush(self):pass
    def close(self):pass
    def sendall(self,raw):self.write(raw)

    def write(self,raw):
        self.request=json.loads(raw);self.queries.append(self.request)

    def readline(self,limit=None):
        r=self.request;reply={'id':r['id'],'ok':True}
        if r['cmd']=='checkpoint_field':self.field=r['field']
        if r['cmd']=='execution_state':
            reply.update(fields=self.field,cycles=self.field*8100000,draws=self.field*100,paused=True,
                         cpu_interpreter_instructions=0,native_misses=int(self.native_miss and self.field>1100),
                         unsupported_instructions=0,unsupported_io=0,failed=False)
        if r['cmd']=='audio_state':
            reply.update(failed=False,dsp_provider='native-hle',dsp_interpreter_instructions=0,
                         dsp_native_misses=0,pcm_frames=self.field*534)
        if r['cmd']=='screenshot':Path(r['path']).write_bytes(b'P6\n1 1\n255\n\x40\x50\x60')
        return (json.dumps(reply)+'\n').encode()


class BiosBenchmarkProtocol(unittest.TestCase):
    def exercise(self,busy=20,native_miss=False):
        with tempfile.TemporaryDirectory() as temporary:
            root=Path(temporary);exe=root/'host.exe';exe.write_bytes(b'test executable, not launchable')
            ipl=root/'ipl.bin';ipl.write_bytes(b'test fixture, not firmware')
            card=root/'owner.raw';card.write_bytes(b'owner data must stay untouched')
            receipt=root/'build.json';receipt.write_text(json.dumps(dict(executable=str(exe),sha256=digest(exe),
                firmware={'identity':{'ipl':digest(ipl)}},runtime_libraries={})))
            a=argparse.Namespace(host_receipt=receipt,ipl=ipl,work_root=root,card_fixture=card,
                session='fake-benchmark',menu='memory-card',timeout=600,live_seconds=0,
                module_receipt=None,benchmark_fields=360,max_system_busy=65)
            host=FakeHost(native_miss)
            ticks=itertools.count(100)
            process=SimpleNamespace(cpu_times=lambda:SimpleNamespace(user=1+host.field/1000,system=.25))
            with patch.object(check_native_bios.subprocess,'Popen',host), \
                 patch.object(check_native_bios.socket,'create_connection',return_value=host), \
                 patch('psutil.Process',return_value=process),patch('psutil.cpu_percent',return_value=busy), \
                 patch.object(check_native_bios.time,'monotonic',side_effect=lambda:next(ticks)), \
                 patch('sys.stdout',new_callable=io.StringIO):
                code=check_native_bios.run(a)
            result=json.loads((root/'sessions/fake-benchmark/result.json').read_text())
            self.assertTrue(result['card_source_unchanged'])
            self.assertEqual(card.read_bytes(),b'owner data must stay untouched')
            self.assertIn('--hidden',host.command);self.assertIn('--mute',host.command)
            self.assertIn('--unpaced',host.command)
            self.assertEqual(host.environment['SDL_AUDIODRIVER'],'dummy')
            return code,result,host

    def test_fixed_guest_fields_are_real_protocol_work_not_route_elapsed_time(self):
        code,result,host=self.exercise()
        self.assertEqual(code,0);self.assertEqual(result['status'],'passed')
        b=result['benchmark'];self.assertEqual(b['status'],'complete')
        self.assertEqual(b['metrics']['fields'],360)
        self.assertEqual(b['metrics']['pcm_frames'],360*534)
        self.assertEqual(b['first']['execution']['fields'],1100)
        self.assertEqual(b['last']['execution']['fields'],1460)
        end=next(i for i,q in enumerate(host.queries) if q['cmd']=='screenshot' and q['path'].endswith('benchmark-end.ppm'))
        # Endpoints include the final real rendered framebuffer observation.
        self.assertTrue(any(q['cmd']=='execution_state' for q in host.queries[end+1:]))
        self.assertEqual(host.queries[-1]['cmd'],'quit')

    def test_busy_host_defers_without_performance_metrics_or_a_pending_process(self):
        code,result,host=self.exercise(busy=90)
        self.assertEqual(code,1);self.assertEqual(result['status'],'resource-deferred')
        self.assertNotIn('benchmark',result)
        self.assertIsNotNone(host.poll())

    def test_late_native_miss_fails_the_sample_even_when_menu_route_passes(self):
        code,result,host=self.exercise(native_miss=True)
        self.assertEqual(code,1);self.assertEqual(result['status'],'failed')
        self.assertEqual(result['benchmark']['status'],'incomplete')
        self.assertNotIn('metrics',result['benchmark'])


if __name__=='__main__':unittest.main()
