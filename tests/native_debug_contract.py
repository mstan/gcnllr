# SPDX-License-Identifier: MIT
"""Exercise the actual local TCP transport; fixture counters are synthetic."""
import json,os,socket,struct,subprocess,sys,tempfile,time,zlib
from pathlib import Path
child=subprocess.Popen([sys.argv[1]],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True,
    creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))
try:
    port=int(child.stdout.readline().strip())
    with socket.create_connection(('127.0.0.1',port)) as connection:
        stream=connection.makefile('rwb');serial=0
        def raw(text):
            stream.write(text.encode()+b'\n');stream.flush();return json.loads(stream.readline())
        def call(cmd,**parameters):
            global serial
            serial+=1
            response=raw(json.dumps(dict(id=serial,cmd=cmd,**parameters)))
            assert response['id']==serial,response
            return response
        assert call('ping')['runtime']=='gcnllr-recompcore'
        assert not raw('{broken')['ok']
        assert call('get_registers')['pc']==0x81300000
        assert call('read_ram',addr=0x80000000,len=4)['data']=='525a52f0'
        assert not call('read_ram',addr=4095,len=2)['ok']
        assert not call('write_ram',addr=4094,hex='a1b2')['ok']
        assert not call('set_input',buttons=-1)['ok']
        assert not call('set_input',stick_x=128.5)['ok']
        assert call('set_input',buttons=255,stick_x=200,substick_y=20)['input_api']==2
        assert call('read_ram',addr=32,len=4)['data']=='ffc81401'
        assert call('set_input',enabled=False)['ok']
        assert call('read_ram',addr=35,len=1)['data']=='00'
        assert not call('set_controller',port=4,connected=1)['ok']
        assert not call('set_controller',port=1,connected=2)['ok']
        assert call('set_controller',port=0,connected=1,buttons=256,stick_x=190)['port']==0
        assert call('set_controller',port=3,connected=1,buttons=1024,stick_x=22,trigger_l=41)['connected']==1
        assert call('read_ram',addr=40,len=16)['data']=='01be0001000000000000000004162901'
        assert call('set_controller',port=3,connected=0)['connected']==0
        assert call('read_ram',addr=40,len=16)['data']=='01be0001000000000000000000800000'
        assert call('pause')['ok']
        assert not call('write_ram',addr=4095,hex='a1b2')['ok']
        assert not call('write_ram',addr=4094,hex='a1g2')['ok']
        assert call('read_ram',addr=4094,len=2)['data']=='0000'
        assert call('write_ram',addr=0x80000ffe,hex='a1B2')['wrote']==2
        assert call('read_ram',addr=4094,len=2)['data']=='a1b2'
        before=call('execution_state')['cycles'];time.sleep(.02)
        assert call('execution_state')['cycles']==before
        assert call('resume')['ok']
        before=call('execution_state')['fields']
        assert call('checkpoint_field',field=before+10)['ok']
        while True:
            status=call('execution_state')
            if status['paused']:break
            time.sleep(.005)
        stopped=status['fields'];time.sleep(.01)
        assert call('execution_state')['fields']==stopped and stopped>=before+10,status
        last_tick=call('replay_state')['tick']
        assert not call('queue_replay_input',tick=last_tick,port=1,connected=1)['ok']
        assert call('queue_replay_input',tick=last_tick+2,port=1,connected=1,buttons=512)['ok']
        assert call('queue_replay_input',tick=last_tick+3,port=2,connected=1,stick_x=75)['ok']
        assert call('read_ram',addr=44,len=4)['data']=='00000000'
        assert call('checkpoint_tick',tick=last_tick+2)['ok']
        while not (replay:=call('replay_state'))['paused']:
            time.sleep(.005)
        assert replay['tick']==last_tick+2 and replay['applied']==1,replay
        assert call('read_ram',addr=44,len=8)['data']=='0280000100000000'
        execution=call('execution_state')
        frame=execution['fields']
        assert execution['native_resume']['self_saved']==frame*4
        costs=call('frame_costs',first_field=frame-1,limit=2)
        assert costs['last_available']==frame and [row['field'] for row in costs['samples']]==[frame-1,frame]
        assert all(row['guest_ns']==100 and row['draws']==2 for row in costs['samples'])
        assert all(row['native_resume']['self_saved']==4 and row['native_resume']['rfi_interrupt']==0
                   and row['sampled_resumes']==1 and row['resume_sample_ns']==75 for row in costs['samples'])
        assert not call('frame_costs',limit=0)['ok']
        with tempfile.TemporaryDirectory(prefix='gcnllr-debug-') as directory:
            path=Path(directory)/'frame.png';capture=call('screenshot',path=str(path))
            assert capture['ok'] and capture['format']=='PNG',capture
            data=path.read_bytes();assert data.startswith(b'\x89PNG\r\n\x1a\n'),data
            assert struct.unpack('>II',data[16:24])==(2,1) and data[24:26]==bytes([8,2]),data
            idat=data.index(b'IDAT');size=struct.unpack('>I',data[idat-4:idat])[0]
            assert zlib.decompress(data[idat+4:idat+4+size])==bytes([0,255,1,0,255,1,0]),data
            assert not call('screenshot',path=str(path))['ok'] # never overwrite
        assert call('quit')['ok']
    assert child.wait()==0
    print('native debug: TCP/JSON, strict input, actual RAM capture, pause/checkpoint and quit passed')
finally:
    if child.poll() is None:child.terminate()
    child.wait()
