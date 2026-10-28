# SPDX-License-Identifier: MIT
"""Prepare matched native experiments without launching games or touching cards."""
import copy
import ast
import json
from pathlib import Path
import sys
import tempfile
import unittest
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
from common import digest
from bios_benchmark import fixed_work
from optimization_matrix import CATALOG, bound_receipt, load_catalog, make_plan, prepare, profile


class Matrix(unittest.TestCase):
    def setUp(self):
        self.data=load_catalog()

    def test_every_opportunity_has_tests_and_a_disposition(self):
        self.assertEqual({c['id'] for c in self.data['cases']},{f'N{i:02}' for i in range(1,38)})
        for c in self.data['cases']:
            self.assertTrue(c['contracts']);self.assertTrue(c['scenarios'])
            self.assertTrue(c['sources']);self.assertTrue(c['metrics'])
            if c['status']!='ab_recipe':self.assertTrue(c['missing'])

    def test_sliced_owner_has_a_separate_floor_without_losing_graphics(self):
        plan=make_plan(self.data,CATALOG,{},['N15']);case=plan['cases'][0]
        self.assertEqual(case['changed_settings'],{'copy_owner':['whole','sliced']})
        self.assertEqual(case['profiles']['A']['gpu_copies'],'composed')
        self.assertEqual(case['profiles']['B']['gpu_copies'],'composed')
        checks=[c for c in case['contract_commands'] if c['suite']=='sliced']
        self.assertTrue(checks);self.assertTrue(all(c['variant']=='B' for c in checks))

    def test_native_gx_recipe_preserves_cpu_and_only_replaces_caller_provider(self):
        recipe=copy.deepcopy(self.data)
        next(c for c in recipe['cases'] if c['id']=='N36')['status']='ab_recipe'
        case=make_plan(recipe,CATALOG,{},['N36'])['cases'][0]
        self.assertEqual(case['changed_settings'],{'firmware_services':['sdk','native-gx']})
        for side in ('A','B'):
            self.assertEqual(case['profiles'][side]['firmware_blocks'],'behaviour')
            self.assertEqual(case['profiles'][side]['firmware_cpu'],'module')

    def test_actual_preparation_never_spawns_builds_or_games(self):
        with tempfile.TemporaryDirectory() as temp, patch('subprocess.Popen',side_effect=AssertionError('launch')):
            out=Path(temp)/'plan'
            plan=prepare(CATALOG,{},out)
            self.assertFalse(plan['runtime_authorized'])
            self.assertEqual(json.loads((out/'plan.json').read_text()),plan)
            for c in plan['cases']:
                self.assertEqual(bool(c['jobs']),c['status']=='ab_recipe')
                self.assertTrue(all(j['kind']=='firmware_menu' for j in c['jobs']))
                self.assertTrue(all(j['unresolved'] for j in c['jobs']))
            with self.assertRaises(FileExistsError):prepare(CATALOG,{},out)

    def test_fixed_work_balanced_orders_and_paced_checks_are_separate(self):
        plan=make_plan(self.data,CATALOG,{},['N15'])
        jobs=plan['cases'][0]['jobs']
        self.assertEqual(len({j['session'] for j in jobs}),len(jobs))
        for workload in ('bios-card','bios-options'):
            run=[j for j in jobs if j['workload']==workload]
            self.assertEqual(''.join(j['variant'] for j in run if j['phase']=='fixed_work'),'ABBABAAB')
            self.assertEqual(''.join(j['variant'] for j in run if j['phase']=='control_aa'),'AA')
            for j in run:
                self.assertEqual('--live-seconds' in j['argv'],j['phase']=='paced')
                self.assertEqual('--benchmark-fields' in j['argv'],j['phase']!='paced')
                self.assertEqual(j['status'],'prepared_not_run')

    def test_prepared_python_commands_use_supported_cli_flags(self):
        root=CATALOG.parents[1]
        plan=make_plan(self.data,CATALOG,{})
        commands=[]
        for case in plan['cases']:
            commands += [r['argv'] for r in case['contract_commands']+case['jobs']+case['comparisons']]
            commands += [c for side in case['builds'].values() for c in side]
        cache={}
        for command in commands:
            if command[1:2]!=['-B'] or not command[2].endswith('.py'):continue
            script=root/command[2]
            if script not in cache:
                tree=ast.parse(script.read_text(encoding='utf-8'))
                cache[script]={a.value for n in ast.walk(tree) if isinstance(n,ast.Call) and
                    isinstance(n.func,ast.Attribute) and n.func.attr=='add_argument' for a in n.args
                    if isinstance(a,ast.Constant) and isinstance(a.value,str) and a.value.startswith('--')}
            supplied={v for v in command[3:] if v.startswith('--')}
            self.assertFalse(supplied-cache[script],(script,supplied-cache[script]))

    def test_effective_provider_groups_and_parked_work_are_not_relabelled(self):
        p=make_plan(self.data,CATALOG,{},['N14','N23','N06'])
        cases={c['id']:c for c in p['cases']}
        self.assertEqual(cases['N14']['changed_settings'],{'gx_sync':['barrier','cooperative']})
        self.assertIn('CP/PE/VI',cases['N14']['evidence'])
        self.assertEqual(cases['N06']['jobs'],[])
        self.assertEqual(cases['N23']['profiles']['A']['dsp'],'aot')
        self.assertIn('--dsp-aot-dir',cases['N23']['builds']['A'][0])
        for overrides in ({'gpu_copies':'composed','gx_worker':'threaded'},
                          {'gpu_copies':'eager'}, {'dsp':'interpreter-development'},
                          {'firmware_blocks':'lean','firmware_cpu':'reference'},
                          {'firmware_services':'native-gx','firmware_cpu':'reference'}, {'made_up_option':True}):
            with self.assertRaises(ValueError):profile(self.data['defaults'],overrides)

    def test_metadata_binding_rejects_wrong_or_incomplete_providers(self):
        with tempfile.TemporaryDirectory() as temp:
            temp=Path(temp);host=temp/'host.json';module=temp/'cpu.json'
            expected=profile(self.data['defaults'],{})
            record={'configuration':{k:v for k,v in expected.items() if k not in ('gx_sync','cycle_cap')},
                    'native_cycle_cap':16384,'providers':{'graphics_synchronization':'ordered streamed batches at earned GPU boundaries'},
                    'executable':'not opened at preparation time','sha256':'f'*64}
            host.write_text(json.dumps(record))
            module.write_text(json.dumps({'configuration':{'firmware_cpu':'module','title_code':False,
                    'physical_mem1_bytes':25165824,'cpu_memory':'guarded'},'module':'not opened','sha256':'e'*64}))
            binding={'host_receipt':str(host),'module_receipt':str(module)}
            self.assertEqual(bound_receipt(binding,expected)['host_receipt_sha256'],digest(host))
            altered=json.loads(module.read_text());altered['configuration']['firmware_blocks']='lean';module.write_text(json.dumps(altered))
            with self.assertRaisesRegex(ValueError,'block provider'):bound_receipt(binding,expected)
            altered['configuration']['firmware_blocks']='reference';module.write_text(json.dumps(altered))
            record['configuration']['gpu_copies']='eager';host.write_text(json.dumps(record))
            with self.assertRaises(ValueError):bound_receipt(binding,expected)
            record['configuration']['gpu_copies']='streamed';host.write_text(json.dumps(record))
            module.write_text(json.dumps({'configuration':{'firmware_cpu':'module','title_code':True}}))
            with self.assertRaises(ValueError):bound_receipt(binding,expected)


class FixedWork(unittest.TestCase):
    def samples(self):
        start={'host_time':10,'process_cpu_seconds':4,
               'execution':dict(fields=1100,cycles=100,draws=10,
                   cpu_interpreter_instructions=0,native_misses=0,unsupported_instructions=0,unsupported_io=0,failed=False),
               'audio':dict(pcm_frames=5,failed=False,dsp_provider='native-hle',dsp_interpreter_instructions=0,dsp_native_misses=0)}
        end=copy.deepcopy(start);end['host_time']=16;end['process_cpu_seconds']=7
        end['execution'].update(fields=1460,cycles=2916000100,draws=190000)
        end['audio']['pcm_frames']=192005
        return start,end

    def test_guest_work_and_cpu_are_distinct_from_presents(self):
        a,b=self.samples();r=fixed_work(a,b,360)
        self.assertEqual(r['vi_fields_per_second'],60)
        self.assertEqual(r['guest_clock_ratio'],1)
        self.assertEqual(r['process_cpu_ms_per_field'],1000*3/360)
        self.assertEqual(r['pcm_frames'],192000)

    def test_incomplete_native_or_nonadvancing_work_cannot_be_a_sample(self):
        for section,key,value in (('execution','fields',1459),('execution','native_misses',1),
                 ('execution','cpu_interpreter_instructions',1),('audio','dsp_interpreter_instructions',1),
                 ('audio','dsp_native_misses',1),('audio','dsp_provider','unknown'),
                 ('execution','cycles',100),('execution','draws',10),('audio','pcm_frames',5)):
            a,b=self.samples();b[section][key]=value
            with self.subTest(key=key),self.assertRaises(ValueError):fixed_work(a,b,360)
        a,b=self.samples();b['audio']['dsp_provider']='native-aot'
        with self.assertRaises(ValueError):fixed_work(a,b,360)


if __name__=='__main__':unittest.main()
