#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Owner-operated native selector; the normal title launcher owns game startup."""
import argparse
from datetime import datetime, timezone
import json
from pathlib import Path
import socket
import subprocess
import tkinter as tk
from tkinter import messagebox, ttk
from common import digest, environment, write_json
from workflow_support import DebugClient


def apply_setup(client, profile, manifest):
    """Apply a local review fixture at a paused, build-specific scene boundary."""
    setup = manifest['setup']
    session = max((profile/'sessions').glob('play-*/session.json'), key=lambda p:p.stat().st_mtime_ns)
    info = json.loads(session.read_text(encoding='utf-8'))
    if (info['debug_port'] != manifest['port'] or info.get('netplay', True) or
            info['build']['executable']['sha256'] != manifest['build'] or
            info['build']['disc']['sha256'] != setup['disc_sha256']):
        raise ValueError('This session does not match the offline review build.')
    if not client.command('replay_state')['paused']:
        raise ValueError('Pause the game here first.')
    # Check every expected byte before making any change. A missing replacement
    # makes a row a guard only. Submit the transition request last.
    writes = []
    for row in setup['memory']:
        addr = int(row['address'], 0)
        old = bytes.fromhex(row['expected'])
        new = bytes.fromhex(row.get('replace', row['expected']))
        if not 0 < len(old) == len(new) <= 2048 or not 0x80000000 <= addr <= 0x81800000-len(old):
            raise ValueError('Invalid scene setup data.')
        if client.command('read_ram', addr=addr, len=len(old))['data'] != old.hex():
            raise ValueError(setup['hint'])
        if new != old:
            writes.append((addr, old.hex(), new.hex()))
    if not writes:
        raise ValueError('No scene changes were specified.')
    undo = []
    try:
        for addr, old, new in writes:
            undo.append((addr, old))
            client.command('write_ram', addr=addr, hex=new)
    except (OSError, RuntimeError):
        try:
            for addr, old in reversed(undo):
                client.command('write_ram', addr=addr, hex=old)
        except (OSError, RuntimeError) as error:
            raise RuntimeError('Setup interrupted. Restart this review before continuing.') from error
        raise


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--manifest',type=Path,required=True)
    args=parser.parse_args()
    manifest=json.loads(args.manifest.read_text(encoding='utf-8'))
    profile=Path(manifest['profile']);profile.mkdir(parents=True,exist_ok=True)
    observations=profile/'owner-observations.json'
    records=json.loads(observations.read_text()) if observations.exists() else {}
    cases=manifest['cases']
    # Multiple games can share one review window and control port.
    targets=manifest.get('targets',{})
    def target(case):
        return targets[case['target']] if 'target' in case else manifest
    active=None
    # A production (development OFF) runtime has no debug transport: omit the
    # port and leave the game controls to the game window itself.
    port=manifest.get('port') or 0
    if type(port) is not int or not (port==0 or 1024<=port<=65535):
        raise SystemExit('The review manifest port must be absent, 0 or 1024-65535')
    root=tk.Tk();root.title(manifest['title']+' review');root.geometry('700x540')
    root.minsize(580,450)
    # Leave the game unopened until the owner explicitly asks for it.
    process=None;client=None;log=None
    selected=0
    status=tk.StringVar(value='Choose a check, then open the launcher and press its Play button.'+
        ('' if port else ' This build has no debug port; use the game window to pause or close it.'))
    choice=tk.StringVar(value=cases[0]['name'])
    picker=ttk.Combobox(root,textvariable=choice,values=[c['name'] for c in cases],state='readonly')
    picker.pack(fill='x',padx=12,pady=12)
    steps=tk.StringVar()
    ttk.Label(root,textvariable=steps,wraplength=650,justify='left').pack(fill='x',padx=12)
    ttk.Label(root,textvariable=status,wraplength=650).pack(fill='x',padx=12,pady=12)
    ttk.Label(root,text='Notes for this check').pack(anchor='w',padx=12)
    notes=tk.Text(root,height=8,wrap='word');notes.pack(fill='both',expand=True,padx=12)

    def save(result=None):
        case=cases[selected]
        if result and process is not None and process.poll() is None and active is not target(case):
            status.set('Close the other game before recording a result for this one.')
            return
        row=records.setdefault(case['id'],{'status':'Pending'})
        row.update(notes=notes.get('1.0','end').strip(),at=datetime.now(timezone.utc).isoformat(),
                   build=target(case)['build'])
        if result:row['status']=result
        write_json(observations,records)
        if result:status.set(case['name']+': '+result)

    def select(event=None):
        nonlocal selected
        if event:save()
        selected=picker.current()
        case=cases[selected];row=records.get(case['id'],{})
        if port:
            setup=target(case).get('setup')
            if setup:
                scene.configure(text=setup['label'])
                scene.pack(before=results,fill='x',padx=14,pady=(0,8))
            else:scene.pack_forget()
        steps.set(case['steps']+'\n\nExpected: '+case['expected'])
        notes.delete('1.0','end');notes.insert('1.0',row.get('notes',''))
        status.set(case['name']+': '+row.get('status','Pending'))

    def command(name,**params):
        nonlocal client
        if client is None:
            status.set('Open the launcher and press Play first.');return None
        try:return client.command(name,**params)
        except (OSError,RuntimeError) as error:
            client.close();client=None;status.set(str(error));return None

    def open_launcher():
        nonlocal process,log,profile,active,client
        if process is not None and process.poll() is None:
            status.set('The current launcher/game is still open.');return
        if port:
            try:
                with socket.create_connection(('127.0.0.1',port),timeout=0.2):
                    messagebox.showerror('Review port busy','Another session is using this review port.');return
            except OSError:pass
        game=target(cases[selected])
        if digest(Path(game['launcher']))!=game['launcher_sha256']:
            messagebox.showerror('Build changed','Prepare a review manifest for the current build.');return
        # Choose the save/controller profile at launch only. Browsing other
        # checks cannot redirect captures or pause commands on a live run.
        if targets:
            host=Path(game['work_root'])/'recompcore-system/native-build.json'
            if json.loads(host.read_text(encoding='utf-8'))['sha256']!=game['build']:
                messagebox.showerror('Runtime changed','Prepare a review manifest for the current game build.')
                return
        if client:
            client.close()
            client=None
        active=game
        profile=Path(cases[selected].get('profile',game['profile']))
        profile.mkdir(parents=True,exist_ok=True)
        if log:log.close()
        log=(profile/'review-launcher.log').open('ab')
        env=environment(profile,playback=True)
        for name in ('LNG_SCRIPT','LNG_TEST_HIDDEN','SDL_AUDIODRIVER','SDL_AUDIO_DRIVER'):
            env.pop(name,None)
        if port and targets:
            env['RECOMP_REVIEW_ENDPOINT_FILE']=str(profile/'review-endpoint.json')
        process=subprocess.Popen([game['launcher'],'--work-root',game['work_root'],
            '--disc',game['disc'],*(('--bios',game['bios']) if game.get('bios') else ()),
            '--profile',str(profile),
            *(('--port',str(port)) if port else ())],env=env,cwd=profile,
            stdout=log,stderr=subprocess.STDOUT,creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))
        status.set('Press Play in the launcher. The game will pause when it connects.' if port else
                   'Press Play in the launcher, then record a result for each check.')

    def poll():
        nonlocal client
        if port and process is not None and process.poll() is None and client is None:
            try:
                client=DebugClient(port,connect_timeout=0.1,read_timeout=2)
                # Pausing a single peer blocks every other seat. Let the
                # lobby own startup for a network match.
                sessions=(profile/'sessions').glob('play-*/session.json')
                latest=max(sessions,key=lambda p:p.stat().st_mtime_ns,default=None)
                info=json.loads(latest.read_text(encoding='utf-8')) if latest else {}
                if info.get('debug_port')==port and info.get('netplay'):
                    status.set('Network match running. Record results here.')
                else:
                    client.command('pause')
                    status.set('Game paused. Press Play / resume when ready.')
            except (OSError,RuntimeError):
                if client:client.close()
                client=None
        elif process is not None and process.poll() is not None and client:
            client.close();client=None
        root.after(500,poll)

    def resume():
        if command('resume') is not None:status.set('Playing — record a result for each check.')

    def pause():
        if command('pause') is not None:status.set('Paused')

    def restart():
        if client is not None:
            command('quit');status.set('Closing normally. Open the launcher again after it exits.')
        else:status.set('Close the existing launcher normally, then open it again.')

    def capture():
        capture=profile/('capture-'+datetime.now().strftime('%Y%m%d-%H%M%S')+'.ppm')
        if command('screenshot',path=str(capture)) is not None:status.set('Captured '+capture.name)

    def setup_scene():
        if client is None:
            status.set('Open the launcher and press Play first.')
            return
        try:
            if active is not target(cases[selected]):
                status.set('Open the selected game first.')
                return
            apply_setup(client, profile, active)
        except (OSError, RuntimeError, KeyError, ValueError, TypeError) as error:
            status.set(str(error))
            return
        status.set('Scene requested. Press Play / resume to continue.')

    buttons=ttk.Frame(root);buttons.pack(fill='x',padx=12,pady=10)
    ttk.Button(buttons,text='Open launcher',command=open_launcher).pack(side='left',padx=2)
    for text,callback in [('Play / resume',resume),('Pause',pause),('Restart',restart),('Capture',capture)]:
        control=ttk.Button(buttons,text=text,command=callback)
        # These drive the debug transport, which a production build lacks.
        if not port:control.state(['disabled'])
        control.pack(side='left',padx=2)
    scene=ttk.Button(root,command=setup_scene)
    if not port:
        ttk.Label(buttons,text='(debug controls need a development build)').pack(side='left',padx=4)
    results=ttk.Frame(root);results.pack(fill='x',padx=12,pady=(0,12))
    for result in ('Pass','Bug found','Deferred'):
        ttk.Button(results,text=result,command=lambda value=result:save(value)).pack(side='left',padx=3)
    ttk.Button(results,text='Save notes',command=save).pack(side='left',padx=3)
    def close():
        save()
        if client:client.close()
        # Closing the selector never stops an active owner game.
        if log:log.close()
        root.destroy()
    picker.bind('<<ComboboxSelected>>',select)
    root.protocol('WM_DELETE_WINDOW',close)
    select();root.after(500,poll);root.mainloop()


if __name__=='__main__':main()
