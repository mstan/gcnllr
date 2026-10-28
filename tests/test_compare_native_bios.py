# SPDX-License-Identifier: MIT
"""Offline pairs cannot qualify mismatched work, changed pixels or busy hosts."""
import copy
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from bios_benchmark import fixed_work
from common import digest
from compare_native_bios import compare


class CompareBios(unittest.TestCase):
    def setUp(self):
        self.temporary=tempfile.TemporaryDirectory();self.addCleanup(self.temporary.cleanup)
        self.paths=[Path(self.temporary.name)/v for v in 'AB']
        self.records=[]
        first={'host_time':10,'process_cpu_seconds':4,
            'execution':dict(fields=1100,cycles=100,draws=10,cpu_interpreter_instructions=0,
                native_misses=0,unsupported_instructions=0,unsupported_io=0,failed=False),
            'audio':dict(pcm_frames=5,failed=False,dsp_provider='native-hle',dsp_interpreter_instructions=0,dsp_native_misses=0)}
        last=copy.deepcopy(first);last['host_time']=16;last['process_cpu_seconds']=7
        last['execution'].update(fields=1460,cycles=2916000100,draws=110000)
        last['audio']['pcm_frames']=192005
        for path in self.paths:
            path.mkdir();frame=path/'field-1100.ppm';frame.write_bytes(b'P6\n1 1\n255\n\x40\x50\x60')
            record={'host':{'source':'fake fixture'},'card_source_unchanged':True,'card_source_sha256':'a'*64,
                'tool_sha256':'b'*64,'tool_inputs':{'bios_benchmark.py':'d'*64},'status':'passed','failure':None,
                'route':[dict(field=1100,input_after_checkpoint=None,execution=first['execution'],
                    audio=first['audio'],capture_sha256=digest(frame))],
                'benchmark':dict(status='complete',first=first,last=copy.deepcopy(last),metrics=fixed_work(first,last,360))}
            self.records.append(record)
        self.save()

    def save(self):
        for path,record in zip(self.paths,self.records):(path/'result.json').write_text(json.dumps(record))

    def test_separates_cpu_saving_from_throughput_and_requires_review(self):
        b=self.records[1]['benchmark'];b['last']['process_cpu_seconds']=6.25;b['last']['host_time']=14
        b['metrics']=fixed_work(b['first'],b['last'],360);self.save()
        result=compare(*self.paths)
        self.assertAlmostEqual(result['observed_cpu_time_saving_percent'],25)
        self.assertAlmostEqual(result['observed_throughput_change_percent'],50)
        self.assertTrue(all(result['work_counts_equal'].values()))
        self.assertFalse(result['qualified_performance'])

    def test_actual_pixel_change_is_retained_and_stale_capture_is_rejected(self):
        frame=self.paths[1]/'field-1100.ppm';frame.write_bytes(b'P6\n1 1\n255\n\x41\x50\x60')
        with self.assertRaises(ValueError):compare(*self.paths)
        self.records[1]['route'][0]['capture_sha256']=digest(frame);self.save()
        result=compare(*self.paths)
        self.assertEqual(result['frames']['1100']['changed_pixels'],1)
        self.assertFalse(result['frames']['1100']['exact'])
        self.assertFalse(result['qualified_performance'])

    def test_load_deferred_pair_never_emits_a_speedup(self):
        self.records[1]['status']='resource-deferred';self.records[1]['failure']='host busy';self.save()
        result=compare(*self.paths)
        self.assertEqual(result['classification'],'resource_deferred')
        self.assertNotIn('observed_cpu_time_saving_percent',result)

    def test_routes_cards_and_native_misses_cannot_be_silently_accepted(self):
        original=copy.deepcopy(self.records[1])
        for mutation in ('card','input','miss'):
            self.records[1]=copy.deepcopy(original)
            if mutation=='card':self.records[1]['card_source_sha256']='c'*64
            if mutation=='input':self.records[1]['route'][0]['input_after_checkpoint']={'buttons':256}
            if mutation=='miss':self.records[1]['benchmark']['last']['execution']['native_misses']=1
            self.save()
            with self.subTest(mutation=mutation),self.assertRaises(ValueError):compare(*self.paths)


if __name__=='__main__':unittest.main()
