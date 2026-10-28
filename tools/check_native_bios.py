# SPDX-License-Identifier: MIT
"""Check a built native provider through real BIOS and controller checkpoints.

Hidden/muted real-reset controller route, with optional fixed-work throughput
or paced audio/cadence intervals. Route elapsed time is not throughput. Images,
audible quality and endurance still require separate qualification.
"""
from __future__ import annotations
import argparse
import json
from pathlib import Path
import shutil
import socket
import subprocess
import time
from common import digest, environment, write_json
from bios_benchmark import fixed_work


class RuntimeLoadDeferred(Exception):
    """A completed/partial functional route is not a performance failure."""


def run(a):
    host = json.loads(a.host_receipt.read_text(encoding='utf-8'))
    exe = Path(host['executable']).resolve()
    if digest(exe) != host['sha256'] or digest(a.ipl) != host['firmware']['identity']['ipl']:
        raise ValueError('Executable/firmware differs from built identity')
    for name, sha in host['runtime_libraries'].items():
        if Path(name).name != name or digest(exe.parent / name) != sha:
            raise ValueError('Runtime closure changed: ' + name)
    session = a.work_root.resolve() / 'sessions' / a.session
    session.mkdir(parents=True, exist_ok=False)
    for name in ('data', 'cache'):
        (session / name).mkdir()
    shutil.copyfile(Path(__file__), session / 'check_native_bios.py')
    original = digest(a.card_fixture) if a.card_fixture else None
    if original:
        shutil.copyfile(a.card_fixture, session / 'MemoryCardA.raw')
        if digest(session / 'MemoryCardA.raw') != original:
            raise ValueError('Card copy changed')
    with socket.socket() as reserved:
        reserved.bind(('127.0.0.1', 0))
        port = reserved.getsockname()[1]
    cmd = [str(exe), str(a.ipl.resolve()), '--boot', '--graphics', str(session / 'data'),
           str(session / 'cache'), '--hidden', '--mute', '--start-paused',
           '--debug-port', str(port), '--guest-seconds', '60', '--dispatch-limit', '2000000000']
    if not a.live_seconds:
        cmd += ['--unpaced']
    if original:
        cmd += ['--card-a', str(session / 'MemoryCardA.raw')]
    module_record=None
    if getattr(a,'module_receipt',None):
        module_record=json.loads(a.module_receipt.read_text())
        module=Path(module_record['module']).resolve()
        if digest(module)!=module_record['sha256']:raise ValueError('CPU module differs from its receipt')
        expected=host.get('configuration',{})
        if expected.get('firmware_cpu')=='module' and module_record.get('configuration',{}).get('firmware_blocks','reference')!=expected.get('firmware_blocks','reference'):
            raise ValueError('CPU block provider differs from host build selection')
        if expected.get('firmware_services')=='module-native' and not module_record.get('configuration',{}).get('local_services'):
            raise ValueError('Selected firmware services require a local native CPU/MEM1 service module')
        cmd+=['--module',str(module)]
    result = {'host': host, 'command': cmd, 'route': [], 'tool_sha256': digest(Path(__file__)),
              'tool_inputs': {name:digest(Path(__file__).parent/name) for name in
                             ('check_native_bios.py','bios_benchmark.py')},
              'card_source_sha256': original, 'qualification': __doc__}
    if module_record:result['cpu_module']=module_record
    child = None
    started = time.monotonic()
    failure = None
    try:
        env = environment(a.work_root)
        env['SDL_VIDEO_WINDOW_ACTIVATE_WHEN_SHOWN'] = '0'
        env['GCN_DSP_AOT_CAPTURE'] = str(session / 'dsp-code')
        env['GCN_DSP_AOT_JOURNAL'] = str(session / 'dsp-native.jsonl')
        env['GCNLLR_FRAME_TIMES'] = str(session / 'frame-times.csv')
        with (session / 'host.log').open('xb') as log:
            child = subprocess.Popen(cmd, cwd=exe.parent, env=env, stdout=log,
                stderr=subprocess.STDOUT, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
            conn = None
            while time.monotonic() - started < 30 and child.poll() is None:
                try:
                    conn = socket.create_connection(('127.0.0.1', port), timeout=.2)
                    break
                except OSError:
                    time.sleep(.05)
            if conn is None:
                raise RuntimeError('No native debug listener')
            with conn, conn.makefile('rwb') as stream:
                conn.settimeout(20)
                serial = 0
                def call(command, **fields):
                    nonlocal serial
                    serial += 1
                    stream.write((json.dumps(dict(id=serial, cmd=command, **fields)) + '\n').encode())
                    stream.flush()
                    raw = stream.readline()
                    if not raw:
                        raise EOFError('Native host closed debug transport')
                    reply = json.loads(raw)
                    if reply.get('id') != serial or not reply.get('ok'):
                        raise RuntimeError(reply)
                    return reply
                # Left selects a BIOS cube face; A enters the selected menu.
                direction={'stick_y':28} if a.menu=='memory-card' else {'stick_x':28}
                for field, pad in ((600, direction), (612, {}),
                                   (900, {'buttons': 0x100}), (910, {}), (1100, None)):
                    call('checkpoint_field', field=field)
                    while not call('execution_state')['paused']:
                        if child.poll() is not None or time.monotonic() - started > a.timeout:
                            raise TimeoutError('BIOS checkpoint route')
                        time.sleep(.1)
                    execution, audio = call('execution_state'), call('audio_state')
                    if any(execution[k] for k in ('cpu_interpreter_instructions', 'native_misses',
                           'unsupported_instructions', 'unsupported_io', 'failed')) or \
                            audio['failed'] or audio['dsp_interpreter_instructions']:
                        raise RuntimeError({'execution': execution, 'audio': audio})
                    if audio['dsp_provider'] not in ('native-hle','native-aot') or audio.get('dsp_native_misses',0):
                        raise RuntimeError('BIOS route requires a known native DSP provider with zero misses')
                    if audio['dsp_provider']=='native-aot':
                        for key in ('dsp_native_instructions','dsp_native_misses','dsp_native_bindings'):
                            if type(audio.get(key)) is not int or audio[key]<0:
                                raise RuntimeError('Incomplete BIOS native DSP counters: '+key)
                        if field==1100 and (not audio['dsp_native_instructions'] or not audio['dsp_native_bindings']):
                            raise RuntimeError('BIOS DSP did not retire bound native code')
                    capture = session / f'field-{field}.ppm'
                    call('screenshot', path=str(capture))
                    result['route'].append({'field': field, 'execution': execution, 'audio': audio,
                        'input_after_checkpoint': pad, 'capture_sha256': digest(capture)})
                    print(f'{a.session}: BIOS field {field}, zero interpreter/misses', flush=True)
                    if pad is not None:
                        call('set_input', **pad)
                if getattr(a,'benchmark_fields',0):
                    import psutil
                    process=psutil.Process(child.pid)
                    limit=getattr(a,'max_system_busy',None)
                    def check_load(value):
                        if limit is not None and value>limit:
                            result['load_deferred']={'busy_percent':value,'limit':limit,
                                'where':'fixed guest-field benchmark'}
                            raise RuntimeLoadDeferred('Runtime measurement deferred: competing machine load')
                    check_load(psutil.cpu_percent(interval=1))
                    def benchmark_sample():
                        cpu=process.cpu_times()
                        return {'host_time':time.monotonic(),'process_cpu_seconds':cpu.user+cpu.system,
                            'execution':call('execution_state'),'audio':call('audio_state')}
                    first=benchmark_sample()
                    result['benchmark']={'first':first,'status':'incomplete','load_samples':[]}
                    call('checkpoint_field',field=1100+a.benchmark_fields)
                    sampled=time.monotonic()
                    while not call('execution_state')['paused']:
                        if child.poll() is not None or time.monotonic()-started>a.timeout:
                            raise TimeoutError('Fixed guest-field BIOS benchmark')
                        if time.monotonic()-sampled>=1:
                            value=psutil.cpu_percent(None)
                            result['benchmark']['load_samples'].append({'seconds':time.monotonic()-sampled,'busy_percent':value})
                            sampled=time.monotonic();check_load(value)
                        time.sleep(.1)
                    # Include completion of the final rendered result. Queued
                    # providers must not earn throughput from unfinished frames.
                    call('screenshot',path=str(session/'benchmark-end.ppm'))
                    last=benchmark_sample();value=psutil.cpu_percent(None);check_load(value)
                    result['benchmark']['load_samples'].append({'seconds':time.monotonic()-sampled,'busy_percent':value})
                    result['benchmark'].update(last=last,status='complete',
                        metrics=fixed_work(first,last,a.benchmark_fields))
                if a.live_seconds:
                    import psutil
                    process=psutil.Process(child.pid)
                    limit=getattr(a,'max_system_busy',None)
                    def guard_load(value,where):
                        if limit is None or value<=limit:return
                        result['load_deferred']={'busy_percent':value,'limit':limit,'where':where}
                        call('pause');call('quit');child.wait(timeout=20)
                        raise RuntimeLoadDeferred('Runtime measurement deferred: competing machine load')
                    if limit is not None:guard_load(psutil.cpu_percent(interval=1),'before timed interval')
                    else:psutil.cpu_percent(None)
                    def sample():
                        cpu=process.cpu_times()
                        return {'host_time':time.monotonic(),'execution':call('execution_state'),
                            'audio':call('audio_state'),'process_cpu_seconds':cpu.user+cpu.system,
                            'system_busy_percent':psutil.cpu_percent(None)}
                    call('resume')
                    warmup=getattr(a,'live_warmup_seconds',0)
                    if warmup:
                        startup_first=sample();time.sleep(warmup);startup_last=sample()
                        result['live_startup']={'first':startup_first,'last':startup_last,
                            'qualification':'Untimed resume/refill interval, reported separately from steady delivery'}
                        guard_load(startup_last['system_busy_percent'],'resume warm-up')
                    samples=[sample()];deadline=time.monotonic()+a.live_seconds
                    result['live']={'menu':a.menu,'samples':samples,'healthy':False,
                        'qualification':'Incomplete interval; do not use for performance acceptance'}
                    while time.monotonic()<deadline:
                        time.sleep(min(1,max(0,deadline-time.monotonic())))
                        samples.append(sample())
                        guard_load(samples[-1]['system_busy_percent'],'timed interval')
                    first,last=samples[0],samples[-1];elapsed=last['host_time']-first['host_time']
                    fields=last['execution']['fields']-first['execution']['fields']
                    audio0,audio1=first['audio'],last['audio']
                    metrics={'seconds':elapsed,'vi_fields_per_second':fields/elapsed,
                        'guest_clock_ratio':(last['execution']['cycles']-first['execution']['cycles'])/elapsed/486000000,
                        'pcm_frames_per_second':(audio1['pcm_frames']-audio0['pcm_frames'])/elapsed,
                        'draws_per_field':(last['execution']['draws']-first['execution']['draws'])/max(fields,1),
                        'underrun_requests':audio1['underrun_requests']-audio0['underrun_requests'],
                        'missing_bytes':audio1['missing_bytes']-audio0['missing_bytes'],
                        'dropped_frames':audio1['dropped_frames']-audio0['dropped_frames'],
                        'process_cpu_seconds':last['process_cpu_seconds']-first['process_cpu_seconds']}
                    result['live']={'menu':a.menu,'samples':samples,'metrics':metrics,
                        'healthy':metrics['vi_fields_per_second']>=59 and not metrics['underrun_requests'] and not metrics['dropped_frames'],
                        'qualification':'Brief paced hidden/dummy-output interval; not audible quality, endurance or matched headroom qualification'}
                    if any(last['execution'][key] for key in ('failed','native_misses','cpu_interpreter_instructions','unsupported_instructions','unsupported_io')) or \
                            audio1['failed'] or audio1['dsp_interpreter_instructions'] or audio1.get('dsp_native_misses',0):
                        raise RuntimeError('Live BIOS native execution failed')
                    call('screenshot',path=str(session/'live-end.ppm'))
                    print(json.dumps(metrics),flush=True)
                call('quit')
            child.wait(timeout=20)
            if child.returncode:
                raise RuntimeError(f'Native host exit {child.returncode}')
            result['dsp_code_images']={p.name:digest(p) for p in sorted((session/'dsp-code').glob('*.bin'))}
            if result['route'][-1]['audio']['dsp_provider']=='native-aot':
                from dsp_coverage import summarize_journal
                result['dsp_journal']=summarize_journal(session/'dsp-native.jsonl')
                if not result['dsp_journal']['zero_fallback']:
                    raise RuntimeError('Incomplete/failed BIOS native DSP journal')
            if a.live_seconds and not result['live']['healthy']:
                failure='BIOS live cadence/audio check failed; see live metrics'
    except RuntimeLoadDeferred as error:
        failure=str(error);result['status']='resource-deferred'
    except Exception as error:
        failure = repr(error)
    finally:
        if child and child.poll() is None:
            child.terminate()
            child.wait(timeout=15)
        result.update(failure=failure, elapsed_seconds=time.monotonic() - started,
                      exit_code=child.returncode if child else None,
                      card_source_unchanged=not original or digest(a.card_fixture) == original)
        result.setdefault('status','failed' if failure else 'passed')
        if not result['card_source_unchanged']:
            result['failure'] = 'Original card changed'
            result['status'] = 'failed'
        write_json(session / 'result.json', result)
    print(json.dumps({'failure': result['failure'], 'evidence': str(session)}, indent=2), flush=True)
    return int(bool(result['failure']))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--work-root', type=Path, required=True)
    p.add_argument('--host-receipt', type=Path, required=True)
    p.add_argument('--module-receipt',type=Path,help='Optional source-verified native CPU/firmware module')
    p.add_argument('--ipl', type=Path, required=True)
    p.add_argument('--card-fixture', type=Path)
    p.add_argument('--session', required=True)
    p.add_argument('--timeout', type=int, default=600)
    p.add_argument('--menu',choices=('options','memory-card'),default='options')
    p.add_argument('--live-seconds',type=float,default=0,help='Optional 0..30 second paced audio/cadence check after the route')
    p.add_argument('--live-warmup-seconds',type=float,default=0,help='Optional 0..5 second untimed resume/refill before steady samples')
    p.add_argument('--max-system-busy',type=float,help='Defer, without classifying performance, if competing CPU load exceeds this percent')
    p.add_argument('--benchmark-fields',type=int,default=0,help='Optional 1..1800 rendered unpaced guest fields after field1100; separate from paced audio testing')
    a = p.parse_args()
    if Path(a.session).name != a.session or a.session in ('.', '..') or a.timeout < 1:
        p.error('Use a simple new session name and positive timeout')
    if not 0<=a.live_seconds<=30:
        p.error('Use 0..30 live seconds')
    if not 0<=a.live_warmup_seconds<=5 or (a.live_warmup_seconds and not a.live_seconds):
        p.error('Use 0..5 warm-up seconds with a live interval')
    if a.max_system_busy is not None and not 0<a.max_system_busy<=100:
        p.error('Use a CPU busy limit in (0,100]')
    if not 0<=a.benchmark_fields<=1800 or (a.benchmark_fields and a.live_seconds):
        p.error('Use 0..1800 benchmark fields, separately from paced live testing')
    raise SystemExit(run(a))


if __name__ == '__main__':
    main()
