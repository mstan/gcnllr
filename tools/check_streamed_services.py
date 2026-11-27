# SPDX-License-Identifier: MIT
"""Actual GPU bytes/PE ordering for the build-selected streamed-copy group.

Run in an isolated output directory. Hidden rendering, no game/media/saves.
The native memory-owner library must be freshly built from resident_memory.c.
This is a hardware contract check, not BIOS/gameplay or speed qualification.
"""
from __future__ import annotations
import argparse
import ctypes as c
import json
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import time
from common import digest,write_json
from check_native_services import GX_ABI,Api,Config,Status,OwnedCopy,ScanoutSpan,BP,WRITE,EPOCH,OWN,ACCESS,RETIRE
from check_native_owned_textures import Rows,Copy,MAT,REL,ManagerConfig,manager_api


def check(library,owner_library,out,sliced_owner=False):
    os.environ['SDL_VIDEO_WINDOW_ACTIVATE_WHEN_SHOWN']='0'
    os.environ['SDL_AUDIODRIVER']='dummy'
    directory=os.add_dll_directory(str(library.parent)) if os.name=='nt' else None
    dll=c.CDLL(str(library));dll.gcnllr_native_gx_get_api.argtypes=[c.c_uint32]
    dll.gcnllr_native_gx_get_api.restype=c.POINTER(Api)
    pointer=dll.gcnllr_native_gx_get_api(GX_ABI)
    if not pointer or not pointer.contents.capabilities&4:raise ValueError('Build the current streamed-copy provider')
    api=pointer.contents;mapi=manager_api(owner_library)
    mem=(c.c_uint8*(24*1024*1024))();pages=(c.c_uint8*(len(mem)//4096))()
    timeline=[];errors=[];owned=[];expected={};finishes=[];early_reads=[];retained_at_finish=[]
    deferred=bool(api.capabilities&16)
    active_token=[0]
    if sliced_owner and (not deferred or not hasattr(mapi,'publish_slices') or not hasattr(mapi,'next_span')):
        raise ValueError('Sliced ownership requires the composed GPU and current sliced manager')
    @MAT
    def materialize(user,item):
        active_token[0]=item.contents.token
        try:return bool(api.materialize(item.contents.token))
        finally:active_token[0]=0
    @REL
    def release(user,item):api.release(item.contents.token)
    mc=ManagerConfig(len(mem),4096,32,pages,len(pages),materialize,release,None)
    manager=mapi.create(c.byref(mc))
    if not manager:raise RuntimeError('Memory owner creation failed')
    @WRITE
    def write(user,address,source,size,flags,width,height,stride):
        if address+size>len(mem) or not flags&2:return 0
        if sliced_owner:
            cursor=address;first=c.c_uint32();length=c.c_uint32()
            while mapi.next_span(manager,active_token[0],cursor,address+size-cursor,c.byref(first),c.byref(length)):
                c.memmove(c.addressof(mem)+first.value,c.cast(source,c.c_void_p).value+first.value-address,length.value)
                timeline.append(('ram',first.value,length.value));cursor=first.value+length.value
        else:c.memmove(c.addressof(mem)+address,source,size);timeline.append(('ram',address,size))
        return 1
    @OWN
    def own(user,item):
        item=OwnedCopy.from_buffer_copy(item.contents)
        rows=Rows(item.address,item.row_bytes,item.rows,item.stride)
        publish=mapi.publish_slices if sliced_owner else mapi.publish
        if not publish(manager,item.token,c.byref(rows),None):return 0
        owned.append(item.token);timeline.append(('own',item.token))
        # Observe while translation is waiting for its owner handoff. This
        # must finish the immutable generation without waiting on the FIFO
        # worker itself. A scheduled service may retire it before returning.
        if len(owned)==1:
            if not mapi.pending(manager,item.address,1) or not mapi.prepare_read(manager,item.address,1):
                errors.append('Early CPU observation failed');return 0
            early_reads.append(item.token);timeline.append(('early-read',item.token))
        return 1
    @ACCESS
    def pending(user,address,size):return mapi.pending(manager,address&0x1fffffff,size)
    @ACCESS
    def prepare(user,address,size):return mapi.prepare_read(manager,address&0x1fffffff,size)
    @RETIRE
    def retire(user,token):
        ok=mapi.complete(manager,token)
        if ok:timeline.append(('complete',token))
        return ok
    @BP
    def bp(user,reg,value):
        if reg!=0x45:return
        if deferred:
            retained_at_finish.append(mapi.stats(manager).owned)
            # A PE observer's subsequent real RAM reads still require the
            # exact bytes, while completion alone leaves ownership deferred.
            for address,(width,height,stride,pixel) in expected.items():
                if not mapi.prepare_read(manager,address,stride*height):errors.append('Post-PE read failed')
        for address,(width,height,stride,pixel) in expected.items():
            for y in range(height):
                actual=bytes(mem[address+y*stride:address+y*stride+width*2])
                padding=bytes(mem[address+y*stride+width*2:address+(y+1)*stride])
                if actual!=pixel*(width//2) or padding!=bytes([0xa5])*(stride-width*2):
                    errors.append('PE completion preceded correct RAM/padding at '+hex(address))
        finishes.append(len(timeline));timeline.append(('finish',value))
    data=out/'data';cache=out/'cache';data.mkdir();cache.mkdir()
    cfg=Config(GX_ABI,b'GameCube streamed copy contract',str(data).encode(),str(cache).encode(),1,
        mem,len(mem),None,bp,write,EPOCH(),EPOCH(),own,pending,prepare,retire)
    started=False
    def send(pairs):
        raw=b''.join(b'\x61'+struct.pack('>I',(reg<<24)|value) for reg,value in pairs)
        raw+=bytes((-len(raw))%32)
        buf=(c.c_uint8*len(raw)).from_buffer_copy(raw)
        if not api.fifo(buf,len(raw)):raise RuntimeError('FIFO rejected')
    def pump(until):
        end=time.monotonic()+15
        while not until():
            if not api.service():raise RuntimeError('GPU effect service failed')
            if time.monotonic()>end:raise TimeoutError('GPU effects stopped advancing')
            time.sleep(.001)
    def require_clean():
        status=Status();api.status(c.byref(status))
        if status.failed or errors:raise RuntimeError(str(errors) if errors else 'Renderer failed')
    try:
        if not api.start(c.byref(cfg)):raise RuntimeError('Streamed provider start failed')
        started=True
        a,b,width,height,stride=0x430000,0x440000,64,5,160
        for address in (a,b):c.memset(c.addressof(mem)+address,0xa5,stride*height)
        # Copy black, then clear red. The owner observes bytes BEFORE any PE
        # token; its explicit read must finish the actual pending generation.
        send([(0x53,(21<<12)|(22<<18)),(0x54,21),(0x49,0),
              (0x4a,((height-1)<<10)|(width-1)),(0x4b,a>>5),(0x4d,stride>>5),
              (0x4e,256),(0x4f,0xffff),(0x50,0),(0x51,0xffffff),(0x52,(1<<14)|(1<<11))])
        pump(lambda:bool(owned))
        if not early_reads:raise RuntimeError('Early CPU observation was not exercised')
        expected[a]=(width,height,stride,bytes([16,128,16,128]))
        send([(0x45,2)]);pump(lambda:len(finishes)>=1);require_clean()
        # Submit two generations of B in one stream: red then blue. The newer
        # token may replace the older one; an old retirement must not touch it.
        send([(0x4b,b>>5),(0x4f,0xff00),(0x50,255),(0x52,(1<<14)|(1<<11)),(0x52,1<<14)])
        expected[b]=(width,height,stride,bytes([41,240,41,110]))
        if deferred:
            pump(lambda:len(owned)>=3)
            # Render the retained streamed generation without materializing it.
            # Compare the actual GPU scanout with independently known YUY2
            # uploaded through the ordinary presentation interface.
            token=owned[-1];pixel=expected[b][3]
            raw=pixel*(width//2)*height;data=(c.c_uint8*len(raw)).from_buffer_copy(raw)
            assert api.present(data,width,height,width*2)
            reference=c.c_uint32();assert api.peek(2,3,2,c.byref(reference))
            plan=ScanoutSpan(token,0,0,len(raw))
            assert api.present_spans(c.byref(plan),1,width,height)==1
            actual=c.c_uint32();assert api.peek(2,3,2,c.byref(actual))
            assert actual.value==reference.value and mapi.pending(manager,b,width*2)
            assert bytes(mem[b:b+width*2])==bytes([0xa5])*(width*2)
        send([(0x45,2)])
        pump(lambda:len(finishes)>=2);require_clean()
        if not api.drain():raise RuntimeError('Ordered drain failed')
        if mapi.stats(manager).owned:raise RuntimeError('Completed copies retained stale ownership')
        if deferred and not any(retained_at_finish):raise RuntimeError('Composed mode eagerly materialized all copies')
        # PE finishes, replacement generations and a CPU overwrite must not
        # demand bytes for GPU-only producers. Completion is a GPU fence, not
        # an excuse to map an image which has no CPU consumer.
        observed=mapi.stats(manager).materializations
        if deferred:
            expected.clear();address=0x450000
            c.memset(c.addressof(mem)+address,0xa5,stride*height)
            for generation in range(2):
                send([(0x4b,address>>5),(0x52,1<<14),(0x45,2)])
                pump(lambda:len(finishes)>=3+generation);require_clean()
                assert mapi.pending(manager,address,width*2)
                assert mapi.stats(manager).materializations==observed
                assert bytes(mem[address:address+width*2])==bytes([0xa5])*(width*2)
            assert mapi.prepare_write(manager,address,stride*height,True)
            c.memset(c.addressof(mem)+address,0x5a,stride*height)
            assert not mapi.stats(manager).owned
            assert mapi.stats(manager).materializations==observed
        if sliced_owner:
            base,temp=0x460000,0x470000;dense=width*2;old_height=8
            c.memset(c.addressof(mem)+base,0xa5,dense*old_height)
            # Clear the full source blue, discarding its unused old image.
            send([(0x49,0),(0x4a,7<<10|width-1),(0x4b,temp>>5),(0x4d,dense>>5),
                  (0x4f,0xff00),(0x50,255),(0x52,(1<<14)|(1<<11)),(0x45,2)])
            assert api.drain() and mapi.prepare_write(manager,temp,dense*old_height,True)
            c.memset(c.addressof(mem)+temp,0x5a,dense*old_height)
            send([(0x4b,base>>5),(0x4f,0xffff),(0x50,0),(0x52,(1<<14)|(1<<11)),(0x45,2)])
            assert api.drain();older=owned[-1]
            send([(0x49,2<<10),(0x4a,1<<10|width-1),(0x4b,(base+2*dense)>>5),
                  (0x52,1<<14),(0x45,2)])
            assert api.drain();newer=owned[-1]
            assert mapi.stats(manager).materializations==observed
            assert bytes(mem[base:base+dense*old_height])==bytes([0xa5])*(dense*old_height)
            blue=bytes([41,240,41,110])*(width//2);red=bytes([82,90,82,240])*(width//2)
            raw=blue*2+red*2+blue*4;upload=(c.c_uint8*len(raw)).from_buffer_copy(raw)
            assert api.present(upload,width,old_height,dense)
            def samples():
                pixels=[]
                for y in range(old_height):
                    pixel=c.c_uint32();assert api.peek(2,3,y,c.byref(pixel));pixels.append(pixel.value)
                return pixels
            reference=samples()
            plan=(ScanoutSpan*3)(ScanoutSpan(older,0,0,2*dense),
                ScanoutSpan(newer,0,2*dense,2*dense),ScanoutSpan(older,4*dense,4*dense,4*dense))
            assert api.present_spans(plan,3,width,old_height) and samples()==reference
            assert mapi.stats(manager).materializations==observed
            # Materialize/overwrite the middle first, then observe the older
            # surviving pieces. It must never resurrect superseded blue bytes.
            assert mapi.prepare_read(manager,base+2*dense,2*dense)
            assert bytes(mem[base+2*dense:base+4*dense])==red*2
            assert mapi.prepare_write(manager,base+2*dense,2*dense,True)
            c.memset(c.addressof(mem)+base+2*dense,0x5a,2*dense)
            assert mapi.prepare_read(manager,base,dense*old_height)
            assert bytes(mem[base:base+dense*old_height])==blue*2+bytes([0x5a])*(2*dense)+blue*4
            observed=mapi.stats(manager).materializations
            assert not mapi.stats(manager).owned
        require_clean()
        result={'result':'passed','abi':GX_ABI,'library':{'path':str(library),'sha256':digest(library)},
            'owner_library':{'path':str(owner_library),'sha256':digest(owner_library)},
            'timeline':timeline,'deferred_ownership_at_finish':retained_at_finish,
            'published_generations':len(owned),'observed_generations':observed,
            'checks':['actual YUY2 bytes and stride padding through required observation',
                'early CPU observation without FIFO wait','overlapping generation retirement',
                'completion progress without new FIFO bytes','ordered drain']+
                (['GPU-only finish/replacement/overwrite without RAM materialization'] if deferred else [])+
                (['partial GPU supersession without download; mixed-generation scanout; later reads preserve newer CPU bytes'] if sliced_owner else []),
            'qualification':'bounded synthetic GPU/owner contract; not gameplay or speed'}
    finally:
        # Keep the owner alive while stop/drain can still deliver queued
        # callbacks. Destroying it first would leave a dangling callback user.
        if started:
            try:
                if not api.drain():errors.append('Final ordered drain failed')
            finally:api.stop()
        if manager:
            if not mapi.destroy(manager):errors.append('Memory ownership did not quiesce')
        if directory:directory.close()
        if errors:raise RuntimeError(str(errors))
    write_json(out/'result.json',result)
    return result


def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--library',required=True,type=Path)
    p.add_argument('--owner-library',required=True,type=Path)
    p.add_argument('--out',required=True,type=Path)
    p.add_argument('--require-demand-readbacks',action='store_true')
    p.add_argument('--sliced-owner',action='store_true')
    p.add_argument('--worker',action='store_true',help=argparse.SUPPRESS)
    a=p.parse_args()
    if a.worker:
        print(json.dumps(check(a.library.resolve(),a.owner_library.resolve(),a.out.resolve(),a.sliced_owner)))
        return
    a.out.mkdir(parents=True,exist_ok=False)
    command=[sys.executable,'-B',str(Path(__file__).resolve()),'--worker',
             '--library',str(a.library.resolve()),'--owner-library',str(a.owner_library.resolve()),
             '--out',str(a.out.resolve())]
    if a.sliced_owner:command.append('--sliced-owner')
    with (a.out/'host.log').open('w',encoding='utf-8') as log:
        run=subprocess.run(command,stdout=log,stderr=subprocess.STDOUT,timeout=120)
    if run.returncode:raise RuntimeError('GPU contract failed; see '+str(a.out/'host.log'))
    result=json.loads((a.out/'result.json').read_text())
    log=(a.out/'host.log').read_text(encoding='utf-8',errors='replace')
    rows=re.findall(r'\[native-copy-async\] queued=(\d+) submissions=(\d+) maps=(\d+) waits=(\d+) allocations=(\d+) capacity=(\d+) pending=(\d+)',log)
    if len(rows)!=1:raise RuntimeError('Missing unambiguous GPU transfer counters')
    result['transfers']=dict(zip(('queued','submissions','maps','waits','allocations','capacity','pending'),map(int,rows[0])))
    if a.require_demand_readbacks:
        if result['transfers']['queued']!=result['observed_generations'] or result['transfers']['maps']!=result['observed_generations']:
            raise RuntimeError('Unread GPU generation caused a transfer or mapping')
        if result['published_generations']<=result['observed_generations']:
            raise RuntimeError('No unobserved generation exercised')
        result['checks'].append('exactly one GPU readback per observed generation; zero for unread generations')
    write_json(a.out/'result.json',result)
    print(json.dumps(result))
if __name__=='__main__':main()
