# SPDX-License-Identifier: MIT
"""Compare retained native BIOS A/B artifacts offline; never launches a host."""
from __future__ import annotations
import argparse
import json
from pathlib import Path
from PIL import Image, ImageChops, ImageStat
from bios_benchmark import fixed_work, require_native
from common import digest, write_json


def compare(baseline: Path, candidate: Path):
    records=[json.loads((p/'result.json').read_text(encoding='utf-8')) for p in (baseline,candidate)]
    a,b=records
    if not all(r['card_source_unchanged'] for r in records) or a['card_source_sha256']!=b['card_source_sha256']:
        raise ValueError('Card fixtures differ or original data changed')
    if a['tool_sha256']!=b['tool_sha256']:
        raise ValueError('Different measurement tools; rebuild a matched experiment')
    if not a.get('tool_inputs') or a['tool_inputs']!=b.get('tool_inputs'):
        raise ValueError('Measurement helper identities differ or are absent')
    routes=[[(e['field'],e['input_after_checkpoint']) for e in r['route']] for r in records]
    if routes[0]!=routes[1] or not routes[0]:
        raise ValueError('Guest routes/inputs differ')
    frames={}
    for x,y in zip(a['route'],b['route']):
        if x['execution']['fields']!=x['field'] or y['execution']['fields']!=y['field']:
            raise ValueError('Incorrect guest checkpoint')
        for entry in (x,y):require_native(entry['execution'],entry['audio'])
        paths=[p/f"field-{x['field']}.ppm" for p in (baseline,candidate)]
        for path,entry in zip(paths,(x,y)):
            if digest(path)!=entry['capture_sha256']:raise ValueError('Capture differs from recorded bytes')
        with Image.open(paths[0]) as im0,Image.open(paths[1]) as im1:
            if im0.size!=im1.size:raise ValueError('Framebuffer geometry differs')
            diff=ImageChops.difference(im0.convert('RGB'),im1.convert('RGB'))
            raw=diff.tobytes()
            frames[str(x['field'])]={'exact':diff.getbbox() is None,'bbox':diff.getbbox(),
                'mean_absolute_channel_error':sum(ImageStat.Stat(diff).mean)/3,
                'changed_pixels':sum(any(raw[i:i+3]) for i in range(0,len(raw),3))}
    result={'baseline':str(baseline),'candidate':str(candidate),
            'raw_receipts_sha256':[digest(p/'result.json') for p in (baseline,candidate)],
            'hosts':[r['host'] for r in records],'frames':frames,
            'qualified_performance':False,'classification':'review_required',
            'qualification':'Offline observations only. Review pixels, workload/host/provider identities, '
                'A/A variation and paired samples. BIOS is not game qualification; audible quality remains separate.'}
    samples=[]
    if any(r['status']!='passed' or r.get('failure') for r in records):
        result['classification']='resource_deferred' if any(r['status']=='resource-deferred' for r in records) else 'failed_route'
        return result
    for record in records:
        sample=record.get('benchmark',{})
        if sample.get('status')!='complete':
            result['classification']='not_a_complete_fixed_work_pair'
            return result
        samples.append(fixed_work(sample['first'],sample['last'],sample['metrics']['fields']))
    if samples[0]['fields']!=samples[1]['fields']:raise ValueError('Different fixed guest work')
    result['samples']=samples
    result['work_counts_equal']={key:samples[0][key]==samples[1][key] for key in ('fields','cycles','draws','pcm_frames')}
    cpu0,cpu1=[s['process_cpu_ms_per_field'] for s in samples]
    hz0,hz1=[s['vi_fields_per_second'] for s in samples]
    if cpu0<=0 or cpu1<=0:raise ValueError('No process CPU accounting')
    result['observed_cpu_time_saving_percent']=100*(1-cpu1/cpu0)
    result['observed_throughput_change_percent']=100*(hz1/hz0-1)
    return result


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--baseline',type=Path,required=True);p.add_argument('--candidate',type=Path,required=True)
    p.add_argument('--out',type=Path,required=True);a=p.parse_args()
    result=compare(a.baseline,a.candidate);write_json(a.out,result)
    print(result['classification'])


if __name__=='__main__':main()
