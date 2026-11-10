# SPDX-License-Identifier: MIT
"""Compare ABI8 providers with identical FIFO and independent display-filter math."""
import argparse
import ctypes as c
import _ctypes
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import sys
import time

ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'tools'))
from check_native_services import GX_ABI,Api,Config,Status,BP,WRITE,EPOCH,OWN,ACCESS
from common import digest,environment

BASELINE=(0,0,21,22,21,0,0)
FILTERED=(4,8,10,12,10,12,8)
BANDS=((255,0,0),(255,0,0),(0,255,0),(0,255,0),(0,0,255),(0,0,255))
WIDTH,HEIGHT,STRIDE=8,6,32

def save(path,value):path.write_text(json.dumps(value,indent=2)+'\n',encoding='utf-8')
def sha(data):return hashlib.sha256(data).hexdigest()
def words(taps):
    return sum(value<<(i*6) for i,value in enumerate(taps[:4])),sum(value<<(i*6) for i,value in enumerate(taps[4:]))
def bp(items):
    data=b''.join(b'\x61'+struct.pack('>I',reg<<24|value) for reg,value in items)
    return data+bytes((-len(data))%32)
def expected(taps):
    # Independent integer transcription of the maintained primary source:
    # gx_raster.c efb_copy_col (three grouped row weights, truncation /64),
    # color_to_yuv (rounded signed coefficients), efb_copy_pack (chroma).
    # Rows are uniform horizontally, so the 1/4+1/2+1/4 chroma stage is unity.
    assert len(taps)==7 and all(0<=value<64 for value in taps) and sum(taps)==64
    weights=(sum(taps[:2]),sum(taps[2:5]),sum(taps[5:]))
    rows=[];colors=[]
    for y in range(HEIGHT):
        inputs=(BANDS[max(0,y-1)],BANDS[y],BANDS[min(HEIGHT-1,y+1)])
        rgb=tuple(min(255,sum(inputs[i][channel]*weights[i] for i in range(3))//64) for channel in range(3))
        red,green,blue=rgb
        yy=(66*red+129*green+25*blue+128)//256
        uu=(-38*red-74*green+112*blue+128)//256
        vv=(112*red-94*green-18*blue+128)//256
        rows.append(bytes([yy+16,uu+128,yy+16,vv+128])*(WIDTH//2));colors.append(list(rgb))
    return b''.join(rows),colors
def scene():
    low,high=words(BASELINE)
    stages=[('setup',bp([(0xfe,0xffffff),(0x40,0x10),(0x41,0x18),(0x43,0),
        (0x4e,256),(0x4d,STRIDE>>5),(0x4b,0x40000>>5),(0x53,low),(0x54,high)]))]
    for y,(ar,gb) in zip((0,2,4),((0xffff,0),(0xff00,0xff00),(0xff00,0xff))):
        stages.append(('clear-band-'+str(y),bp([(0x49,y<<10),(0x4a,(1<<10)|(WIDTH-1)),
            (0x4f,ar),(0x50,gb),(0x51,0xffffff),(0x52,(1<<14)|(1<<11)|3),(0x45,2)])))
    for name,address,taps in [('middle-only',0x50000,BASELINE),('nontrivial',0x51000,FILTERED)]:
        low,high=words(taps)
        stages.append((name,bp([(0x49,0),(0x4a,((HEIGHT-1)<<10)|(WIDTH-1)),
            (0x4b,address>>5),(0x53,low),(0x54,high),(0x52,(1<<14)|3),(0x45,2)])))
    return stages

def worker(library,out):
    out.mkdir(parents=True,exist_ok=True)
    os.environ.update(environment(out/'environment'))
    os.environ.update(SDL_AUDIO_DRIVER='dummy',SDL_WINDOW_ACTIVATE_WHEN_SHOWN='0',GCNLLR_GPU_VALIDATE='1')
    directory=os.add_dll_directory(str(library.parent)) if os.name=='nt' else None
    dll=c.CDLL(str(library));dll.gcnllr_native_gx_get_api.argtypes=[c.c_uint32]
    dll.gcnllr_native_gx_get_api.restype=c.POINTER(Api)
    api=dll.gcnllr_native_gx_get_api(GX_ABI).contents
    mem=(c.c_uint8*(24*1024*1024))();events=[];copies=[];errors=[]
    @BP
    def observe_bp(user,reg,value):
        if reg==0x45:events.append('finish')
    @WRITE
    def write(user,address,pointer,size,flags,width,height,stride):
        if flags!=1 or width*2>stride or size<height*stride or address+height*stride>len(mem):
            errors.append('Invalid callback layout');return 0
        raw=c.string_at(pointer,size)
        for y in range(height):
            c.memmove(c.addressof(mem)+address+y*stride,c.cast(pointer,c.c_void_p).value+y*stride,width*2)
        copies.append({'address':address,'size':size,'flags':flags,'width':width,'height':height,'stride':stride,'bytes':raw})
        events.append('copy');return 1
    for folder in ('data','cache'):(out/folder).mkdir(exist_ok=True)
    config=Config(GX_ABI,b'GameCube filter contract',str(out/'data').encode(),str(out/'cache').encode(),
        1,mem,len(mem),None,observe_bp,write,EPOCH(),EPOCH(),OWN(),ACCESS(),ACCESS())
    result={'scope':'Synthetic ABI8 display-copy filter only; no title/boot/performance claim',
        'library':str(library),'sha256':digest(library),'abi':8,'source_peeks':{},'cases':[],
        'runtime_dlls':[{'path':str(path),'sha256':digest(path)} for path in sorted(library.parent.glob('*.dll'))],
        'fifo_sha256':sha(b''.join(data for _,data in scene())),
        'fifo_stages':[{'name':name,'bytes':len(data),'sha256':sha(data)} for name,data in scene()]}
    started=False
    try:
        assert api.start(c.byref(config)),'Provider initialization failed';started=True
        for name,data in scene():
            if name in ('middle-only','nontrivial'):
                peeks=[]
                for y,rgb in enumerate(BANDS):
                    value=c.c_uint32()
                    assert api.peek(0,1,y,c.byref(value)),'Source peek unavailable'
                    expected_color=0xff000000|rgb[0]<<16|rgb[1]<<8|rgb[2]
                    assert value.value==expected_color,(name,y,hex(value.value),hex(expected_color))
                    peeks.append(f'{value.value:08x}')
                result['source_peeks'][name]=peeks
                address=0x50000 if name=='middle-only' else 0x51000
                c.memset(c.addressof(mem)+address,0xa5,HEIGHT*STRIDE)
                begin=len(events);copy_begin=len(copies)
            for offset in range(0,len(data),32):
                part=(c.c_uint8*32).from_buffer_copy(data[offset:offset+32])
                assert api.fifo(part,32),'FIFO rejected'
            assert api.drain(),'Ordered drain rejected'
            if name not in ('middle-only','nontrivial'):continue
            assert len(copies)==copy_begin+1 and events[begin:]==['copy','finish'],events[begin:]
            copy=copies[-1];assert (copy['address'],copy['width'],copy['height'],copy['stride'])==(address,WIDTH,HEIGHT,STRIDE)
            active=b''.join(bytes(mem[address+y*STRIDE:address+y*STRIDE+WIDTH*2]) for y in range(HEIGHT))
            assert all(bytes(mem[address+y*STRIDE+WIDTH*2:address+(y+1)*STRIDE])==bytes([0xa5])*(STRIDE-WIDTH*2) for y in range(HEIGHT))
            target,colors=expected(BASELINE if name=='middle-only' else FILTERED)
            for suffix,raw in [('active',active),('expected',target),('callback',copy['bytes']),('ram',bytes(mem[address:address+HEIGHT*STRIDE]))]:
                (out/(name+'-'+suffix+'.bin')).write_bytes(raw)
            result['cases'].append({'name':name,'taps':list(BASELINE if name=='middle-only' else FILTERED),
                'expected_filtered_rgb':colors,'actual_yuy2_pairs':[list(active[y*WIDTH*2:y*WIDTH*2+4]) for y in range(HEIGHT)],
                'expected_yuy2_pairs':[list(target[y*WIDTH*2:y*WIDTH*2+4]) for y in range(HEIGHT)],
                'matches_expected':active==target,'active_sha256':sha(active),'expected_sha256':sha(target),
                'different_byte_offsets':[i for i,(a,b) in enumerate(zip(active,target)) if a!=b],
                'ordering':events[begin:],'stride_padding_preserved':True,
                'callback':{key:value for key,value in copy.items() if key!='bytes'}})
        status=Status();api.status(c.byref(status))
        assert not status.failed and not errors,(status.failed,errors)
        result.update(status='completed',matches_expected=all(case['matches_expected'] for case in result['cases']),
            callback_errors=errors,fifo_bytes=status.bytes,draws=status.draws,display_copies=status.displays)
    except BaseException as error:
        result.update(status='execution-failed',failure=repr(error));raise
    finally:
        if started:api.stop()
        if os.name=='nt':_ctypes.FreeLibrary(dll._handle)
        if directory:directory.close()
        save(out/'result.json',result)
    return result

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--software',type=Path);parser.add_argument('--native',type=Path)
    parser.add_argument('--out',type=Path,required=True)
    parser.add_argument('--worker',type=Path,help=argparse.SUPPRESS)
    args=parser.parse_args();out=args.out.resolve();out.mkdir(parents=True,exist_ok=True)
    if args.worker:worker(args.worker.resolve(),out);return 0
    if not args.software or not args.native:parser.error('Both --software and --native are required')
    stages=scene();(out/'fifo.bin').write_bytes(b''.join(data for _,data in stages))
    receipt={'scope':'Same synthetic ABI8 display-copy FIFO, independent expected arithmetic; no integrated/title/performance claim',
        'test_source':{'path':str(Path(__file__).resolve()),'sha256':digest(Path(__file__))},'workers':[]}
    for name,library in [('software',args.software),('native',args.native)]:
        argv=[sys.executable,str(Path(__file__).resolve()),'--worker',str(library.resolve()),'--out',str(out/name)]
        save(out/(name+'-command.json'),{'argv':argv,'cwd':str(ROOT)})
        with (out/(name+'.log')).open('wb') as log:
            result=subprocess.run(argv,cwd=ROOT,env=environment(out/'controller-environment'),stdout=log,stderr=subprocess.STDOUT,
                timeout=45,creationflags=getattr(subprocess,'BELOW_NORMAL_PRIORITY_CLASS',0))
        receipt['workers'].append({'name':name,'argv':argv,'exit':result.returncode})
        if result.returncode:
            receipt.update(status='execution-failed');save(out/'receipt.json',receipt)
            print((out/(name+'.log')).read_text(errors='replace'));return result.returncode
    software=json.loads((out/'software/result.json').read_text(encoding='utf-8'))
    native=json.loads((out/'native/result.json').read_text(encoding='utf-8'))
    assert software['fifo_sha256']==native['fifo_sha256']==sha((out/'fifo.bin').read_bytes())
    receipt.update(status='matched' if software['matches_expected'] and native['matches_expected'] else 'differences-found',
        fifo_sha256=software['fifo_sha256'],software=software,native=native,
        providers_equal=[a['active_sha256']==b['active_sha256'] for a,b in zip(software['cases'],native['cases'])])
    save(out/'receipt.json',receipt)
    print(json.dumps({'status':receipt['status'],'same_fifo':receipt['fifo_sha256'],
        'software_matches_expected':software['matches_expected'],'native_matches_expected':native['matches_expected'],
        'providers_equal':receipt['providers_equal']},indent=2),flush=True)
    return 0 if receipt['status']=='matched' else 1

if __name__=='__main__':raise SystemExit(main())
