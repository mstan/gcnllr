# SPDX-License-Identifier: MIT
"""Check a built native provider through real BIOS and controller checkpoints.

Hidden/muted functional evidence only. Checkpoint pauses preclude speed/audio
qualification. Images and input response still require inspection.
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
           str(session / 'cache'), '--hidden', '--mute', '--unpaced', '--start-paused',
           '--debug-port', str(port), '--guest-seconds', '60', '--dispatch-limit', '2000000000']
    if original:
        cmd += ['--card-a', str(session / 'MemoryCardA.raw')]
    result = {'host': host, 'command': cmd, 'route': [], 'tool_sha256': digest(Path(__file__)),
              'card_source_sha256': original, 'qualification': __doc__}
    child = None
    started = time.monotonic()
    failure = None
    try:
        env = environment(a.work_root)
        env['SDL_VIDEO_WINDOW_ACTIVATE_WHEN_SHOWN'] = '0'
        env['GCN_DSP_AOT_CAPTURE'] = str(session / 'dsp-code')
        env['GCN_DSP_AOT_JOURNAL'] = str(session / 'dsp-native.jsonl')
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
                for field, pad in ((600, {'stick_x': 28}), (612, {}),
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
    except Exception as error:
        failure = repr(error)
    finally:
        if child and child.poll() is None:
            child.terminate()
            child.wait(timeout=15)
        result.update(failure=failure, elapsed_seconds=time.monotonic() - started,
                      exit_code=child.returncode if child else None,
                      card_source_unchanged=not original or digest(a.card_fixture) == original)
        if not result['card_source_unchanged']:
            result['failure'] = 'Original card changed'
        write_json(session / 'result.json', result)
    print(json.dumps({'failure': result['failure'], 'evidence': str(session)}, indent=2), flush=True)
    return int(bool(result['failure']))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--work-root', type=Path, required=True)
    p.add_argument('--host-receipt', type=Path, required=True)
    p.add_argument('--ipl', type=Path, required=True)
    p.add_argument('--card-fixture', type=Path)
    p.add_argument('--session', required=True)
    p.add_argument('--timeout', type=int, default=600)
    a = p.parse_args()
    if Path(a.session).name != a.session or a.session in ('.', '..') or a.timeout < 1:
        p.error('Use a simple new session name and positive timeout')
    raise SystemExit(run(a))


if __name__ == '__main__':
    main()
