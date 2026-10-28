# SPDX-License-Identifier: MIT
"""Validate/prepare optimization A/B experiments without building or launching.

The catalog includes specifications for missing implementations. Only ab_recipe
entries produce BIOS runtime commands. Even those require frozen build receipts
before they are marked bound. This tool intentionally has no runtime executor.
"""
from __future__ import annotations
import argparse
import collections
import json
from pathlib import Path
import re
import sys
from common import ROOT, digest, write_json

CATALOG = ROOT / 'profiles/optimization-cases.json'
VALUES = {
    'firmware_cpu': ('reference', 'module'), 'firmware_blocks': ('reference', 'prepared','lean','lean-memory','behaviour'),
    'firmware_services': ('original', 'sdk','native-gx'), 'firmware_access': ('checked','spans'), 'graphics': ('aurora', 'software'),
    'dsp': ('hle', 'aot'), 'sdk': ('hle', 'lle'), 'title_math': (False, True),
    'service_stack': ('coupled', 'independent', 'native-video', 'native-memory'), 'scheduler': ('immediate', 'lagged'),
    'native_rel': ('checked', 'observed'), 'memory_cache': ('hash', 'visible', 'watch'),
    'gx_worker': ('threaded', 'synchronous'), 'gx_sync': ('barrier', 'cooperative'),
    'gpu_copies': ('eager', 'resident', 'streamed', 'composed'),
    'copy_owner': ('auto','whole','sliced'), 'gx_submission': ('segmented','batched','queued'),
    'gx_completion': ('physical','owned')}
STATUSES = {'ab_recipe', 'needs_implementation', 'needs_fixture', 'reassess', 'parked_title'}


def profile(defaults, overrides):
    unknown = set(overrides) - set(defaults)
    if unknown:
        raise ValueError('Unknown provider settings: ' + str(sorted(unknown)))
    p = dict(defaults, **overrides)
    for key, values in VALUES.items():
        if p[key] not in values:
            raise ValueError('Invalid provider ' + key)
    if type(p['title_math']) is not bool or type(p['cycle_cap']) is not int or not 1 <= p['cycle_cap'] <= 65536:
        raise ValueError('Invalid title-math/cycle-cap type or range')
    if p['gpu_copies'] in ('streamed', 'composed') and p['gx_sync'] != 'cooperative':
        raise ValueError('Declare effective cooperative sync for streamed copies')
    if p['gpu_copies'] == 'composed' and p['gx_worker'] != 'synchronous':
        raise ValueError('Composed group requires owner translation')
    if p['service_stack']=='native-memory' and p['gx_worker']!='synchronous':
        raise ValueError('Native memory publisher requires owner translation')
    if p['graphics'] == 'software' and (p['gpu_copies'] != 'eager' or
            p['gx_sync'] != 'barrier' or p['gx_worker'] != 'synchronous'):
        raise ValueError('Declare software graphics effective eager/synchronous group')
    if p['gx_sync'] == 'cooperative' and p['gx_worker'] == 'synchronous' and p['gpu_copies'] == 'eager':
        raise ValueError('Owner cooperative group requires observed copies')
    if p['memory_cache'] == 'watch' and (p['gx_worker'] == 'threaded' or p['native_rel'] == 'observed'):
        raise ValueError('Conflicting write observers/concurrent writers')
    if p['firmware_blocks'] in ('lean','lean-memory','behaviour') and p['firmware_cpu']!='module':
        raise ValueError('Lean blocks require the native CPU module')
    if p['copy_owner']=='auto':p['copy_owner']='sliced' if p['gpu_copies']=='composed' else 'whole'
    if p['copy_owner']=='sliced' and p['gpu_copies']!='composed':raise ValueError('Sliced ownership requires composed graphics')
    if p['gx_submission']!='segmented' and p['gpu_copies']!='composed':raise ValueError('Batched/queued submission requires composed graphics')
    if p['gx_completion']=='owned' and p['gpu_copies']!='composed':raise ValueError('Owned completion requires composed graphics')
    if p['firmware_access']=='spans' and p['firmware_services'] not in ('sdk','native-gx'):raise ValueError('Firmware spans require native SDK services')
    if p['firmware_services']=='native-gx' and p['firmware_cpu']!='module':raise ValueError('Native GX services require the native CPU module')
    return p


def load_catalog(path=CATALOG):
    data = json.loads(path.read_text(encoding='utf-8'))
    if data['schema'] != 1 or not data['cases']:
        raise ValueError('Unknown or empty opportunity catalog')
    profile(data['defaults'], {})
    seen = set()
    for case in data['cases']:
        if not re.fullmatch(r'N\d{2}', case['id']) or case['id'] in seen:
            raise ValueError('Invalid/duplicate case ID')
        seen.add(case['id'])
        if case['status'] not in STATUSES or case['priority'] not in (1, 2, 3):
            raise ValueError('Invalid disposition/priority')
        for key in ('title', 'system', 'evidence', 'metrics', 'sources', 'scenarios', 'contracts', 'workloads'):
            if not case[key]:
                raise ValueError(case['id'] + ' has no ' + key)
        for source in case['sources']:
            checked_path(source)
        for suite in case['contracts']:
            contract = data['contract_suites'][suite]
            for source in contract['files']:
                checked_path(source)
            if not contract['commands']:
                raise ValueError('Contract suite has no commands: ' + suite)
        for name in case['workloads']:
            data['workloads'][name]
        if case['status'] == 'ab_recipe':
            a, b = [profile(data['defaults'], case['ab'][v]) for v in ('control', 'candidate')]
            if a == b:
                raise ValueError('A and B select identical providers: ' + case['id'])
        elif not case['missing']:
            raise ValueError('Unimplemented case must name the missing work')
    return data


def checked_path(name):
    path = (ROOT / name).resolve()
    if not path.is_relative_to(ROOT.resolve()) or not path.is_file():
        raise ValueError('Missing/outside source: ' + name)
    return path


def expand(argv, values):
    return [re.sub(r'\{([a-z_]+)\}', lambda m: str(values.get(m[1], m[0])), str(arg)) for arg in argv]


def unresolved(argv):
    return sorted(set(re.findall(r'\{([a-z_]+)\}', ' '.join(argv))))


def build_commands(p, values):
    argv = ['{python}', '-B', 'tools/recompcore_build.py', '--work-root', '{work_root}',
            '--firmware-native', '{firmware_native}', '--jobs', '1']
    for key, value in p.items():
        if key == 'title_math':
            if value:
                argv.append('--title-math')
        else:
            flag = 'gx-copies' if key == 'gpu_copies' else key.replace('_', '-')
            argv += ['--' + flag, str(value)]
    if p['dsp'] == 'aot':
        argv += ['--bios', '{bios_directory}', '--dsp-aot-dir', '{dsp_aot_directory}']
    freeze = ['{python}', '-B', 'tools/freeze_native.py', '--receipt',
              '{work_root}/recompcore-system/native-build.json', '--out', '{frozen_host}']
    return [expand(argv, values), expand(freeze, values)]


def bound_receipt(binding, expected):
    """Inspect metadata only. The runtime checker verifies actual binary hashes."""
    path = Path(binding['host_receipt']).resolve()
    host = json.loads(path.read_text(encoding='utf-8'))
    declared = dict(host['configuration'], cycle_cap=host['native_cycle_cap'])
    sync = host['providers']['graphics_synchronization']
    if sync in ('full observation barriers', 'synchronous software completion'):
        declared['gx_sync'] = 'barrier'
    elif sync.startswith(('nonblocking PE completion', 'ordered streamed')):
        declared['gx_sync'] = 'cooperative'
    else:
        raise ValueError('Unknown receipt graphics synchronization contract')
    if declared != expected:
        differences = {k: [declared.get(k), expected.get(k)] for k in set(declared) | set(expected)
                       if declared.get(k) != expected.get(k)}
        raise ValueError('Receipt differs from experiment: ' + json.dumps(differences))
    result = {'host_receipt': str(path), 'host_receipt_sha256': digest(path), 'host': host,
              'actual_binary_verification': 'pending at runtime; metadata binding only'}
    if expected['firmware_cpu'] == 'module':
        module_path = Path(binding['module_receipt']).resolve()
        module = json.loads(module_path.read_text(encoding='utf-8'))
        c = module['configuration']
        if c.get('firmware_blocks','reference')!=expected['firmware_blocks']:
            raise ValueError('CPU block provider differs from experiment')
        if c.get('firmware_cpu') != 'module' or c.get('title_code') is not False or \
                c.get('physical_mem1_bytes') != 25165824 or c.get('cpu_memory') != 'guarded':
            raise ValueError('Binding requires the BIOS-only guarded physical MEM1 module')
        result.update(module_receipt=str(module_path), module_receipt_sha256=digest(module_path), module=module)
    elif binding.get('module_receipt'):
        raise ValueError('Reference BIOS CPU comparison must not load an overriding CPU module')
    return result


def runtime_jobs(case, workload_id, workload, side_values):
    # Separate own-process reset routes. No cross-build snapshots; each run
    # warms the menu through field1100 before measuring the same guest work.
    phases = [('warmup', v) for v in 'AB'] + [('control_aa', 'A')] * 2 + \
             [('fixed_work', v) for v in 'ABBABAAB'] + [('paced', v) for v in 'AB']
    jobs = []
    for index, (phase, variant) in enumerate(phases):
        values = side_values[variant]
        session = f"opt-{case['id'].lower()}-{workload_id}-{index:02}-{variant.lower()}"
        argv = ['{python}', '-B', 'tools/check_native_bios.py', '--work-root', '{work_root}',
                '--host-receipt', '{host_receipt}', '--ipl', '{ipl}', '--card-fixture', '{card_fixture}',
                '--menu', workload['menu'], '--session', session, '--timeout', '600',
                '--max-system-busy', '65']
        if values['profile']['firmware_cpu'] == 'module':
            argv += ['--module-receipt', '{module_receipt}']
        if phase == 'paced':
            argv += ['--live-seconds', str(workload['live_seconds']),
                     '--live-warmup-seconds', str(workload['warmup_seconds'])]
        else:
            argv += ['--benchmark-fields', str(workload['fields'])]
        command = expand(argv, values)
        jobs.append(dict(phase=phase, variant=variant, session=session, argv=command,
                         unresolved=unresolved(command), use_for_throughput=phase=='fixed_work',
                         status='prepared_not_run', kind=workload['kind'], workload=workload_id,
                         package=case['id']))
    return jobs


def make_plan(data, catalog_path, bindings, selected=None):
    inputs = dict(bindings.get('inputs', {}))
    inputs.setdefault('python', sys.executable)
    inputs.setdefault('ctest', 'ctest')
    plan = {'schema': 1, 'owner_issue': data['owner_issue'], 'campaign': data['campaign'],
            'catalog': str(catalog_path.resolve()), 'catalog_sha256': digest(catalog_path),
            'tool_sha256': digest(Path(__file__)), 'status': 'prepared_not_run',
            'measurement_tools_sha256': {name:digest(ROOT/'tools'/name) for name in
                ('check_native_bios.py','bios_benchmark.py','compare_native_bios.py')},
            'runtime_authorized': False, 'cases': [],
            'policy': 'No executor/automatic retry. Runtime/load testing is deferred by owner. '
            'Later reserve shared benchmark slot and record host/GPU/driver/compiler/load; '
            'hash-check actual closure, inspect actual pixels and native counters. '
            'Neutral or positive per game; shared failures are separate; no auto promotion.'}
    for case in data['cases']:
        if selected and case['id'] not in selected:
            continue
        row = dict(case, profiles={}, builds={}, bindings={}, jobs=[], comparisons=[], contract_commands=[])
        row['parked_workloads'] = [w for w in case['workloads'] if data['workloads'][w]['kind']=='game']
        sides = {}
        if case['status'] == 'ab_recipe':
            for letter, side in (('A', 'control'), ('B', 'candidate')):
                p = profile(data['defaults'], case['ab'][side])
                values = dict(inputs, profile=p)
                values['frozen_host'] = '{artifact_root}/'+case['id']+'/'+letter
                values['frozen_host'] = expand([values['frozen_host']], inputs)[0]
                values['host_receipt'] = values['frozen_host']+'/native-build.json'
                values['module_receipt'] = inputs.get('module_receipt', '{module_receipt}')
                values['case_output'] = expand(['{case_output}/'+case['id']+'/'+letter],inputs)[0]
                binding = bindings.get('cases', {}).get(case['id'], {}).get(letter)
                if binding:
                    record = bound_receipt(binding, p)
                    values.update({k:record[k] for k in ('host_receipt','module_receipt') if k in record})
                    row['bindings'][letter] = record
                    for k in ('reference_tests','system_tests','audio_tests','transport_tests','dsp_tests','owner_library','sliced_owner_library'):
                        if k in binding:
                            values[k]=binding[k]
                    directory = Path(record['host']['executable']).parent
                    library = 'gcnllr-native-gx.dll' if p['graphics']=='aurora' else 'gcnllr-software-gx.dll'
                    values['gx_library' if p['graphics']=='aurora' else 'software_library']=str(directory/library)
                row['profiles'][letter] = p
                row['builds'][letter] = build_commands(p, values)
                sides[letter] = values
            row['changed_settings'] = {k:[row['profiles']['A'][k],row['profiles']['B'][k]]
                                       for k in data['defaults'] if row['profiles']['A'][k]!=row['profiles']['B'][k]}
            for w in case['workloads']:
                if data['workloads'][w]['status'] == 'route_available':
                    jobs=runtime_jobs(case,w,data['workloads'][w],sides)
                    row['jobs'] += jobs
                    aa=[j for j in jobs if j['phase']=='control_aa']
                    timed=[j for j in jobs if j['phase']=='fixed_work']
                    pairs=[aa]+[timed[i:i+2] for i in range(0,len(timed),2)]
                    for index,pair in enumerate(pairs):
                        # Report every comparison as A then B regardless of run order.
                        pair=sorted(pair,key=lambda j:j['variant'])
                        argv=['{python}','-B','tools/compare_native_bios.py',
                              '--baseline','{work_root}/sessions/'+pair[0]['session'],
                              '--candidate','{work_root}/sessions/'+pair[1]['session'],
                              '--out','{case_output}/'+case['id']+'/'+w+f'-pair-{index}.json']
                        command=expand(argv,inputs)
                        row['comparisons'].append(dict(argv=command,unresolved=unresolved(command),
                            kind='control_aa' if index==0 else 'ab_pair',status='prepared_not_run'))
            row['readiness'] = 'receipts_bound_not_run' if len(row['bindings'])==2 else 'needs_frozen_build_bindings'
        else:
            row['readiness'] = case['status']
        for values in sides.values():
            if values['profile']['graphics']=='software':
                native=next((v for v in sides.values() if v['profile']['graphics']=='aurora'),None)
                if native and 'gx_library' in native:
                    values['gx_library']=native['gx_library']
        # Contract fixtures target each implementation, not merely whichever
        # library happens to be in a shared build directory after configuring B.
        for letter, values in (sides or {'specification':dict(inputs,case_output='{case_output}/'+case['id'])}).items():
            for suite in case['contracts']:
                graphics=values.get('profile',{}).get('graphics')
                if (suite in ('gpu','streamed') and graphics=='software') or (suite=='software' and graphics=='aurora'):
                    continue
                if suite=='streamed' and values.get('profile',{}).get('gpu_copies') not in (None,'streamed','composed'):
                    continue
                if suite=='sliced' and values.get('profile',{}).get('copy_owner') not in (None,'sliced'):
                    continue
                for argv in data['contract_suites'][suite]['commands']:
                    command = expand(argv, values)
                    if command[0] == inputs['ctest']:
                        command.append('--no-tests=error')
                    # The actual GPU suite needs to know whether FIFO decoding
                    # runs concurrently. Its resident sub-check is spawned by it.
                    if 'tools/check_native_services.py' in command and values.get('profile',{}).get('gx_worker')=='threaded':
                        command.append('--threaded')
                    row['contract_commands'].append({'suite':suite,'variant':letter,'argv':command,
                        'unresolved':unresolved(command),'status':'prepared_not_run',
                        'gaps':data['contract_suites'][suite].get('gaps',[])})
        plan['cases'].append(row)
    if selected and set(selected) != {c['id'] for c in plan['cases']}:
        raise ValueError('Unknown selected case')
    return plan


def prepare(catalog, bindings, out, selected=None):
    data = load_catalog(catalog)
    plan = make_plan(data, catalog, bindings, selected)
    out.mkdir(parents=True, exist_ok=False)
    write_json(out/'plan.json', plan)
    example = {'inputs': {k:'FILL_'+k.upper() for k in
               ('work_root','artifact_root','firmware_native','ipl','card_fixture','module_receipt',
                'reference_tests','system_tests','audio_tests','transport_tests','dsp_tests',
                'gx_library','software_library','owner_library','case_output','bios_directory','dsp_aot_directory')},
               'cases': {c['id']:{v:{'host_receipt':'FILL_FROZEN_HOST_RECEIPT',
                                      **({'module_receipt':'FILL_BIOS_MODULE_RECEIPT'}
                                         if c['profiles'][v]['firmware_cpu']=='module' else {})}
                                   for v in 'AB'} for c in plan['cases'] if c['profiles']}}
    write_json(out/'bindings.example.json',example)
    lines = ['# Prepared GameCube optimization A/B plan', '', plan['policy'], '',
             'Commands are argv arrays with repository-root cwd. Braced fields are unresolved inputs.',
             'Run nothing until runtime testing is resumed. Build variants serially and freeze each',
             'closure before reconfiguring the shared build tree. BUILD_TESTING=ON contract trees',
             'must exist; no-tests is an error. Each run copies the card and uses isolated data/cache.',
             'Warmups do not share a persistent shader cache. Fixed work excludes reset/warm-up cost.',
             'Inspect case missing/scenarios before qualification; prepared does not mean passed.', '',
             '| Case | Disposition | Readiness | Runtime jobs |', '|---|---|---|---|']
    lines += [f"| {c['id']} | {c['status']} | {c['readiness']} | {len(c['jobs'])} |" for c in plan['cases']]
    (out/'README.md').write_text('\n'.join(lines)+'\n',encoding='utf-8')
    return plan


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--catalog',type=Path,default=CATALOG)
    sub = parser.add_subparsers(dest='action',required=True)
    sub.add_parser('validate')
    p = sub.add_parser('prepare')
    p.add_argument('--bindings',type=Path)
    p.add_argument('--out',type=Path,required=True)
    p.add_argument('--case',action='append',dest='cases')
    a = parser.parse_args()
    data = load_catalog(a.catalog)
    if a.action == 'prepare':
        bindings = json.loads(a.bindings.read_text(encoding='utf-8')) if a.bindings else {}
        plan = prepare(a.catalog,bindings,a.out,a.cases)
        print(json.dumps({'out':str(a.out),'cases':len(plan['cases']),
                          'jobs_prepared_not_run':sum(len(c['jobs']) for c in plan['cases']),
                          'runtime_authorized':False}))
    else:
        print(json.dumps({'cases':len(data['cases']),
                          'dispositions':dict(collections.Counter(c['status'] for c in data['cases'])),
                          'runtime_launched':False}))


if __name__ == '__main__':
    main()
