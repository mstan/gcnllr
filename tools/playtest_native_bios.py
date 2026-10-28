# SPDX-License-Identifier: MIT
"""Leave a receipt-verified real BIOS running in a normal window with audio.

Uses a disposable card copy. Preparation ends by releasing injected input and
the debug transport; the owner keeps the running process after this tool exits.
"""
import argparse
import json
from pathlib import Path
import shutil
import socket
import subprocess
import time

from bios_benchmark import require_native
from common import digest, environment, write_json


def launch(a):
    host = json.loads(a.host_receipt.read_text(encoding='utf-8'))
    module = json.loads(a.module_receipt.read_text(encoding='utf-8'))
    exe, cpu = Path(host['executable']), Path(module['module'])
    if digest(exe) != host['sha256'] or digest(cpu) != module['sha256'] or \
            digest(a.ipl) != host['firmware']['identity']['ipl']:
        raise ValueError('Executable, CPU module or IPL differs from receipt')
    for name, sha in host['runtime_libraries'].items():
        if Path(name).name != name or digest(exe.parent / name) != sha:
            raise ValueError('Runtime dependency differs: ' + name)
    if module['configuration']['firmware_blocks'] != host['configuration']['firmware_blocks']:
        raise ValueError('CPU and host providers differ')
    if Path(a.session).name != a.session or a.session in ('.', '..'):
        raise ValueError('Use a new simple session name')
    session = a.work_root.resolve() / 'sessions' / a.session
    session.mkdir(parents=True, exist_ok=False)
    for name in ('data', 'cache'):
        (session / name).mkdir()
    card_hash = digest(a.card_fixture)
    card = session / 'MemoryCardA.raw'
    shutil.copyfile(a.card_fixture, card)
    if digest(card) != card_hash:
        raise ValueError('Card copy differs')
    with socket.socket() as reservation:
        reservation.bind(('127.0.0.1', 0))
        port = reservation.getsockname()[1]
    argv = [str(exe), str(a.ipl.resolve()), '--boot', '--module', str(cpu),
            '--graphics', str(session / 'data'), str(session / 'cache'),
            '--card-a', str(card), '--debug-port', str(port), '--start-paused',
            '--guest-seconds', '3600', '--dispatch-limit', '1000000000000']
    env = environment(a.work_root, playback=True)
    for name in ('GCNLLR_MMIO_PROFILE', 'GCNLLR_GX_PROFILE', 'GCNLLR_FIRMWARE_PROFILE',
                 'AURORA_SYNC_PIPELINES', 'GCNLLR_RETAIL_VERIFY', 'GCNLLR_RETAIL_VERIFY_THROW'):
        env.pop(name, None)
    env['GCNLLR_FRAME_TIMES'] = str(session / 'frame-times.csv')
    record = dict(status='preparing', host_receipt=str(a.host_receipt.resolve()),
                  module_receipt=str(a.module_receipt.resolve()), host=host, module=module,
                  argv=argv, port=port, card_source_sha256=card_hash,
                  scope='Owner visual/audio BIOS validation; not endurance or speed qualification')
    write_json(session / 'handoff.json', record)
    with (session / 'host.log').open('xb') as log:
        child = subprocess.Popen(argv, cwd=exe.parent, env=env, stdout=log,
            stderr=subprocess.STDOUT, creationflags=getattr(subprocess, 'CREATE_NO_WINDOW', 0))
    record['pid'] = child.pid
    try:
        start = time.monotonic()
        connection = None
        while child.poll() is None and time.monotonic() - start < 30:
            try:
                connection = socket.create_connection(('127.0.0.1', port), timeout=.5)
                break
            except OSError:
                time.sleep(.1)
        if connection is None:
            raise RuntimeError('BIOS debug listener did not start')
        with connection, connection.makefile('rwb') as stream:
            connection.settimeout(30)
            serial = 0

            def call(command, **fields):
                nonlocal serial
                serial += 1
                stream.write((json.dumps(dict(id=serial, cmd=command, **fields)) + '\n').encode())
                stream.flush()
                reply = json.loads(stream.readline())
                if reply.get('id') != serial or not reply.get('ok'):
                    raise RuntimeError(reply)
                return reply

            direction = {'stick_y': 28} if a.menu == 'memory-card' else {'stick_x': 28}
            for field, pad in ((600, direction), (612, {}),
                               (900, {'buttons': 0x100}), (910, {}), (1100, None)):
                call('checkpoint_field', field=field)
                while not call('execution_state')['paused']:
                    if child.poll() is not None or time.monotonic() - start > 180:
                        raise RuntimeError('BIOS preparation failed; see host.log')
                    time.sleep(.1)
                require_native(call('execution_state'), call('audio_state'))
                if pad is not None:
                    call('set_input', **pad)
            call('screenshot', path=str(session / 'ready.ppm'))
            call('set_input', enabled=False)
            call('resume')
            time.sleep(2)
            first = dict(host_time=time.monotonic(), execution=call('execution_state'), audio=call('audio_state'))
            time.sleep(5)
            last = dict(host_time=time.monotonic(), execution=call('execution_state'), audio=call('audio_state'))
            require_native(last['execution'], last['audio'])
            if last['audio']['muted'] or last['audio']['driver'] == 'dummy':
                raise RuntimeError('Owner handoff requires real unmuted audio')
            if last['execution']['fields'] <= first['execution']['fields'] or \
                    last['audio']['pcm_frames'] <= first['audio']['pcm_frames']:
                raise RuntimeError('BIOS or audio did not advance')
            call('screenshot', path=str(session / 'running.ppm'))
            record.update(first=first, last=last, status='running-owner-validation',
                          injected_input_released=True, normal_window=True,
                          audio_output=last['audio']['driver'])
        if child.poll() is not None:
            raise RuntimeError('BIOS exited before handoff')
        if digest(a.card_fixture) != card_hash:
            raise ValueError('Source card changed')
        write_json(session / 'observations.json', dict(checks=[
            dict(id='card-rendering', status='pending', notes='',
                 steps='Inspect icon animation, banner, text and selection while moving between slots.'),
            dict(id='audio-controls', status='pending', notes='',
                 steps='Listen while moving and opening a card entry; check crackles, slow audio or stalls.'),
            dict(id='menus-window', status='pending', notes='',
                 steps='Return with B, enter another BIOS menu and resize the normal window.')]))
    except BaseException as error:
        record.update(status='failed', failure=repr(error))
        if child.poll() is None:
            child.terminate()
            child.wait(timeout=20)
        raise
    finally:
        write_json(session / 'handoff.json', record)
    print(json.dumps(dict(status=record['status'], pid=child.pid, session=str(session),
                          port=port, audio=record['audio_output'])), flush=True)


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    for name in ('work-root', 'host-receipt', 'module-receipt', 'ipl', 'card-fixture'):
        p.add_argument('--' + name, type=Path, required=True)
    p.add_argument('--session', required=True)
    p.add_argument('--menu', choices=('memory-card', 'options'), default='memory-card')
    launch(p.parse_args())
