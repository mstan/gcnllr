# SPDX-License-Identifier: MIT
"""ROM-free FIFO regressions for independently configured TEV state.

The eager Config layout and Api prefix below are copied explicitly from the
frozen software111 ABI7 header. ABI8 retains this layout; no current checker
or enlarged status struct is imported when exercising the old negative DLL.
"""
import argparse
import ctypes as c
import hashlib
import json
import os
from pathlib import Path
import struct

WRITE=c.CFUNCTYPE(c.c_int,c.c_void_p,c.c_uint32,c.POINTER(c.c_uint8),
                 c.c_uint32,c.c_uint32,c.c_uint32,c.c_uint32,c.c_uint32)
class Config(c.Structure):
    _fields_=[('abi',c.c_uint32),('title',c.c_char_p),('data',c.c_char_p),('cache',c.c_char_p),
              ('hidden',c.c_uint32),('mem1',c.POINTER(c.c_uint8)),('mem1_size',c.c_uint32),
              ('user',c.c_void_p),('bp',c.c_void_p),('write',WRITE),('epoch',c.c_void_p),
              ('texture_epoch',c.c_void_p),('own',c.c_void_p),('pending',c.c_void_p),('prepare',c.c_void_p)]
START=c.CFUNCTYPE(c.c_int,c.POINTER(Config))
FIFO=c.CFUNCTYPE(c.c_int,c.POINTER(c.c_uint8),c.c_uint32)
DRAIN=c.CFUNCTYPE(c.c_int)
PEEK=c.CFUNCTYPE(c.c_int,c.c_uint32,c.c_uint16,c.c_uint16,c.POINTER(c.c_uint32))
STOP=c.CFUNCTYPE(None)
class ApiPrefix(c.Structure):
    _fields_=[('abi',c.c_uint32),('start',START),('fifo',FIFO),('drain',DRAIN),
              ('status_unused',c.c_void_p),('peek',PEEK),('stop',STOP)]

def check(library,abi):
    dll_directory=os.add_dll_directory(str(library.parent)) if os.name=='nt' else None
    dll=c.CDLL(str(library))
    dll.gcnllr_native_gx_get_api.argtypes=[c.c_uint32]
    dll.gcnllr_native_gx_get_api.restype=c.POINTER(ApiPrefix)
    pointer=dll.gcnllr_native_gx_get_api(abi)
    if not pointer:raise RuntimeError('Requested ABI is unavailable')
    api=pointer.contents
    assert api.abi==abi
    mem=(c.c_uint8*(24*1024*1024))()
    @WRITE
    def write(user,address,data,size,flags,width,height,stride):
        return int(address<=len(mem) and size<=len(mem)-address)
    config=Config(abi,b'TEV state contract',b'unused',b'unused',1,mem,len(mem),None,
                  None,write,None,None,None,None,None)
    streams=[];results=[]
    def raw(data):
        streams.append(data.hex())
        source=(c.c_uint8*len(data)).from_buffer_copy(data)
        assert api.fifo(source,len(data)) and api.drain()
    def bp(reg,value):return b'\x61'+struct.pack('>I',(reg<<24)|value)
    def regs(items):raw(b''.join(bp(reg,value) for reg,value in items))
    def cp(reg,value):return b'\x08'+bytes([reg])+struct.pack('>I',value)
    def f(values):return struct.pack('>'+'f'*len(values),*values)
    def xf(reg,words):return b'\x10'+struct.pack('>I',((len(words)//4-1)<<16)|reg)+words
    def start():
        assert api.start(c.byref(config))
        raw(cp(0x50,(1<<9)|(1<<13))+cp(0x60,0)+cp(0x70,1|(4<<1)|(5<<14))+
            cp(0x80,0)+cp(0x90,0)+xf(0,f([1,0,0,0,0,1,0,0,0,0,1,0]))+
            xf(0x101a,f([320,-240,16777215,662,582,16777215]))+
            xf(0x1020,f([1,0,1,0,-1,0])+struct.pack('>I',1))+
            xf(0x1009,struct.pack('>I',1))+xf(0x100e,struct.pack('>I',1))+
            xf(0x1010,struct.pack('>I',1))+xf(0x103f,struct.pack('>I',0)))
        regs([(0,0x10),(0x20,(342<<12)|342),(0x21,(981<<12)|821),
              (0x59,171|(171<<10)),(0x28,0),(0x40,16),(0x41,0x18),(0x43,0),
              (0xf3,0x3f0000),(0xf6,4),(0xf7,14),
              (0xc1,(5<<4)|(7<<7)|(7<<10)|(7<<13)|(1<<19))])
    def words(rgb,constant=False):
        r,g,b=rgb;select=(1<<23) if constant else 0
        return [(0xe2,select|r|(255<<12)),(0xe3,select|b|(g<<12))]
    def program(arg,konst=False,half=False):
        value=(arg|(15<<4)|(15<<8)|(15<<12)|(1<<19))
        if half:value=15|(13<<4)|(2<<8)|(15<<12)|(1<<19)|(1<<22)
        regs([(0xc0,value),(0xf6,4|((13 if konst else 0)<<4))])
    def draw(label,rgb):
        quad=b'\x80\0\4'
        for x,y in [(-.1,-.1),(.1,-.1),(.1,.1),(-.1,.1)]:
            quad+=f([x,y,.5])+bytes([255]*4)
        raw(quad)
        samples=[]
        for x,y in [(295,221),(300,225),(310,235),(320,240),(330,245),(340,255)]:
            color=c.c_uint32();assert api.peek(0,x,y,c.byref(color))
            samples.append({'x':x,'y':y,'argb':f'{color.value:08x}'})
        expected=0xff000000|(rgb[0]<<16)|(rgb[1]<<8)|rgb[2]
        results.append({'case':label,'expected_argb':f'{expected:08x}',
                        'samples':samples,'passed':all(int(v['argb'],16)==expected for v in samples)})
    # Register1 and Konst1 share E2/E3 addresses but have independent latches.
    normal=(32,96,160);konst=(192,64,16)
    start();program(2);regs(words(normal)+words(konst,True))
    draw('normal_retained_when_konst_written_last',normal);api.stop()
    start();program(14,konst=True);regs(words(konst,True)+words(normal))
    draw('konst_retained_when_normal_written_last',konst)
    # Same final BP words, different hidden bank: cached DrawCfg must change.
    changed=(16,128,224);regs(words(changed,True)+words(normal))
    draw('hidden_konst_bank_change_invalidates_cached_config',changed)
    # RA/BG pairs update independently, preserving the other pair's bytes.
    regs([(0xe2,(1<<23)|80|(255<<12))]+words(normal))
    draw('konst_ra_only_preserves_bg',(80,128,224));api.stop()
    # One pixel reads configured Reg1 then writes the HALF-selector result back to Reg1.
    # Every pixel starts at the configured value; no spatial decay is valid.
    start();program(2,half=True);regs(words((128,96,64)))
    draw('general_pixel_register_inputs_reset_each_pixel',(65,48,32));api.stop()
    # A fresh device lifetime starts with zero registers, not prior latches.
    start();program(2);draw('register_latches_reset_on_start',(0,0,0));api.stop()
    if dll_directory:dll_directory.close()
    return {'abi':abi,'library':str(library),'library_sha256':hashlib.sha256(library.read_bytes()).hexdigest(),
            'result':'passed' if all(row['passed'] for row in results) else 'failed',
            'cases':results,'fifo_streams_hex':streams,
            'oracle':'Independent positive byte values, direct TEV register/konst selection, and the integer HALF-selector equation (v*129+128)>>8 for128/96/64; no game data.',
            'scope':'Hidden eager software FIFO contract only; no title fix or performance claim'}

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--library',type=Path,required=True)
    parser.add_argument('--abi',type=int,choices=(7,8),required=True)
    parser.add_argument('--out',type=Path,required=True)
    args=parser.parse_args();result=check(args.library.resolve(),args.abi)
    args.out.write_text(json.dumps(result,indent=2)+'\n',encoding='utf-8')
    print(json.dumps({'result':result['result'],'cases':[(r['case'],r['passed'],r['samples'][0]['argb']) for r in result['cases']]}))
    raise SystemExit(0 if result['result']=='passed' else 1)
