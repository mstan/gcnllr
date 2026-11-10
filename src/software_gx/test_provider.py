# SPDX-License-Identifier: MIT
"""ROM-free ABI11 tests using actual FIFO bytes and independently known pixels."""
import argparse
import ctypes as c
import json
import os
from pathlib import Path
import struct
import sys

ROOT=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(ROOT/'tools'))
from check_native_services import Api,Config,Status,BP,WRITE,EPOCH,OWN,ACCESS

def check(library):
    directory=os.add_dll_directory(str(library.parent)) if os.name=='nt' else None
    dll=c.CDLL(str(library))
    dll.gcnllr_native_gx_get_api.argtypes=[c.c_uint32]
    dll.gcnllr_native_gx_get_api.restype=c.POINTER(Api)
    dll.gcnllr_software_gx_identity_v1.restype=c.c_char_p
    assert dll.gcnllr_software_gx_identity_v1()==b'software-gx-abi11-serial-eager-v1'
    assert not dll.gcnllr_native_gx_get_api(6)
    api=dll.gcnllr_native_gx_get_api(11).contents
    assert api.abi==11 and api.capabilities==0
    assert not api.materialize and not api.release and not api.present_copy
    mem=(c.c_uint8*(24*1024*1024))()
    writes=[];events=[];reject=[False];reenter=[False]
    @WRITE
    def write(user,address,data,size,flags,width,height,stride):
        events.append('copy')
        writes.append((address,size,flags,width,height,stride,c.string_at(data,size)))
        if reenter[0]:api.fifo(None,0)
        if reject[0]:return 0
        if flags:
            for y in range(height):c.memmove(c.addressof(mem)+address+y*stride,
                c.cast(data,c.c_void_p).value+y*stride,width*2)
        else:c.memmove(c.addressof(mem)+address,data,size)
        return 1
    @BP
    def bp(user,reg,value):events.append((reg,value))
    config=Config(11,b'Software GX contract',b'unused',b'unused',1,mem,len(mem),None,
        bp,write,EPOCH(),EPOCH(),OWN(),ACCESS(),ACCESS())
    def raw(data,fragment=False):
        if fragment:
            for byte in data:
                p=(c.c_uint8*1)(byte)
                assert api.fifo(p,1)
            return True
        p=(c.c_uint8*len(data)).from_buffer_copy(data)
        return bool(api.fifo(p,len(data)))
    def regs(items,fragment=False):
        return raw(b''.join(b'\x61'+struct.pack('>I',(reg<<24)|value) for reg,value in items),fragment)
    def color(depth=0,x=1,y=1):
        v=c.c_uint32();assert api.peek(depth,x,y,c.byref(v));return v.value
    def state():
        v=Status();api.status(c.byref(v));return v
    def start():
        writes.clear();events.clear();reject[0]=False;reenter[0]=False
        assert api.start(c.byref(config))
    def setup(address=0x10000,width=8,height=4,stride=32):
        # Center taps sum to64: valid identity copy filtering, independent of
        # unspecified power-on tap state. Color/depth write masks enabled.
        assert regs([(0x40,16),(0x41,0x18),(0x43,0),(0x49,0),
            (0x4a,((height-1)<<10)|(width-1)),(0x4b,address>>5),(0x4d,stride>>5),
            (0x4e,256),(0x53,(21<<12)|(22<<18)),(0x54,21)],True)
    start();setup()
    address=0x10000
    c.memset(c.addressof(mem)+address,0xa5,128)
    # Copy black before clearing red, then publish red before finish/token.
    assert regs([(0x4f,0xffff),(0x50,0),(0x51,0x123456),(0x52,(1<<14)|(1<<11))],True)
    assert color()==0xffff0000 and color(1)==0x123456
    assert writes[-1][-1][:16]==bytes([16,128,16,128])*4
    assert regs([(0x52,1<<14),(0x45,2),(0x47,0x3456),(0x48,0x789a)])
    assert events[-4:]==['copy',(0x45,2),(0x47,0x3456),(0x48,0x789a)]
    for y in range(4):
        assert bytes(mem[address+y*32:address+y*32+16])==bytes([82,90,82,240])*4
        assert bytes(mem[address+y*32+16:address+(y+1)*32])==bytes([0xa5])*16
    assert regs([(0x4f,0xff00),(0x50,255),(0x52,(1<<14)|(1<<11)),(0x52,1<<14)])
    assert color()==0xff0000ff
    assert bytes(mem[address:address+16])==bytes([41,240,41,110])*4
    assert api.present(c.cast(c.addressof(mem)+address,c.POINTER(c.c_uint8)),8,4,32)
    assert color(2,2,1)==0xff0000ff
    # BP0x50's reserved high byte must not leak into the clear's red channel.
    # The same blue clear must retain its color, exact YUY2 rows and padding.
    blue_clear=color();blue_copy=bytes(mem[address:address+128])
    assert regs([(0x50,0xa700ff),(0x52,(1<<14)|(1<<11)),(0x52,1<<14)])
    assert color()==blue_clear==0xff0000ff
    assert bytes(mem[address:address+128])==blue_copy
    for y in range(4):
        assert bytes(mem[address+y*32:address+y*32+16])==bytes([41,240,41,110])*4
        assert bytes(mem[address+y*32+16:address+(y+1)*32])==bytes([0xa5])*16
    assert api.present(c.cast(c.addressof(mem)+address,c.POINTER(c.c_uint8)),8,4,32)
    assert color(2,2,1)==0xff0000ff
    # One-shot BP mask must preserve alpha and reset before the following write.
    assert regs([(0xfe,0xff),(0x4f,0x123456),(0x52,(1<<14)|(1<<11))])
    assert color()==0xff5600ff
    # Z16 target0xB writes precisely one32-byte tile, preserving row pitch.
    c.memset(c.addressof(mem)+0x20000,0xa5,64)
    assert regs([(0x43,3),(0x4a,(3<<10)|3),(0x4b,0x20000>>5),(0x4d,2),(0x52,11<<3)])
    assert writes[-1][:3]==(0x20000,32,0)
    assert bytes(mem[0x20000:0x20020])==bytes([0x12,0x34])*16
    assert bytes(mem[0x20020:0x20040])==bytes([0xa5])*32
    assert not state().failed
    api.stop()
    # Actual transformed/rasterized green quad over a red clear.
    start();setup(width=640,height=480,stride=1280)
    assert regs([(0x4f,0xffff),(0x50,0),(0x51,0xffffff),(0x52,(1<<14)|(1<<11))])
    def cp(reg,value):return b'\x08'+bytes([reg])+struct.pack('>I',value)
    def xf(reg,words):return b'\x10'+struct.pack('>I',((len(words)//4-1)<<16)|reg)+words
    def f(values):return struct.pack('>'+'f'*len(values),*values)
    setup_raw=cp(0x50,(1<<9)|(1<<13))+cp(0x60,0)+cp(0x70,1|(4<<1)|(5<<14))+cp(0x80,0)+cp(0x90,0)
    setup_raw+=xf(0,f([1,0,0,0,0,1,0,0,0,0,1,0]))
    setup_raw+=xf(0x1018,struct.pack('>I',0))+xf(0x101a,f([320,-240,16777215,662,582,16777215]))
    setup_raw+=xf(0x1020,f([1,0,1,0,-1,0])+struct.pack('>I',1))
    setup_raw+=xf(0x1009,struct.pack('>I',1))+xf(0x100e,struct.pack('>I',1))
    setup_raw+=xf(0x1010,struct.pack('>I',1))+xf(0x103f,struct.pack('>I',0))
    assert raw(setup_raw)
    assert regs([(0,0x10),(0x20,(342<<12)|342),(0x21,(981<<12)|821),
        (0x59,171|(171<<10)),(0x28,0),(0xf3,0x3f0000),(0xf6,4),(0xf7,14),
        (0xc0,10|(15<<4)|(15<<8)|(15<<12)|(1<<19)),
        (0xc1,(5<<4)|(7<<7)|(7<<10)|(7<<13)|(1<<19))])
    quad=b'\x80\0\4'
    for x,y in [(-.5,-.5),(.5,-.5),(.5,.5),(-.5,.5)]:quad+=f([x,y,.5])+bytes([0,255,0,255])
    assert raw(quad)
    actual=color(0,320,240)
    assert actual==0xff00ff00,hex(actual)
    assert color(0,20,20)==0xffff0000
    assert state().draws==1 and not state().failed
    # A byte-fed display list reads the caller's current physical MEM1. It
    # must not retain the previous contents after an ordinary CPU mutation.
    dl=0x30000
    c.memmove(c.addressof(mem)+dl,quad,len(quad))
    assert raw(b'\x40'+struct.pack('>II',dl,len(quad)))
    blue=quad.replace(bytes([0,255,0,255]),bytes([0,0,255,255]))
    c.memmove(c.addressof(mem)+dl,blue,len(blue))
    assert raw(b'\x40'+struct.pack('>II',dl,len(blue)))
    assert color(0,320,240)==0xff0000ff and state().draws==3
    # Unsupported raster work is latched, even when the donor trap's logging
    # site has already fired in a previous session.
    point=b'\xb8\0\1'+f([0,0,.5])+bytes([255]*4)
    assert not raw(point) and state().failed
    api.stop()
    # A callback failure, invalid list, unsupported gamma, or reentrant entry
    # must not report a subsequent PE completion.
    for kind in ('callback','list','recursion','gamma','reentrant'):
        start();setup();events.clear()
        if kind=='callback':reject[0]=True
        if kind=='reentrant':reenter[0]=True
        if kind=='list':ok=raw(b'\x40'+struct.pack('>II',len(mem)-16,32)+b'\x61\x45\0\0\2')
        elif kind=='recursion':
            recursive=b'\x40'+struct.pack('>II',0x30000,9)
            c.memmove(c.addressof(mem)+0x30000,recursive,len(recursive));ok=raw(recursive)
        else:ok=regs([(0x52,(1<<14)|(128 if kind=='gamma' else 0)),(0x45,2)])
        assert not ok and state().failed and not any(isinstance(e,tuple) for e in events),kind
        api.stop()
    config.hidden=0
    assert not api.start(c.byref(config)) # Explicit missing-presenter failure.
    if directory:directory.close()
    return {'abi':11,'identity':'software-gx-abi11-serial-eager-v1','result':'passed',
        'fragmented_fifo':True,'copy_before_clear_and_pe':True,'exact_black_red_blue_yuy2':True,
        'stride_padding':True,'bp_mask':True,'z16_target_0xb':True,
        'z16_depth_input':'0x123456','z16_expected_pair':[0x12,0x34],'z16_padding_preserved':32,
        'color_depth_scanout_peeks':True,
        'clear_reserved_bp50_ignored':True,'clear_bp50_with_reserved_bits':'0xa700ff',
        'actual_transformed_quad':True,'live_display_list_mutation':True,'unsupported_raster_failure':True,
        'terminal_callback_list_gamma_reentrancy':True,
        'qualification':'ROM-free software-provider contract only; integrated boot/title/performance unqualified'}

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--library',required=True,type=Path)
    parser.add_argument('--out',type=Path)
    args=parser.parse_args()
    result=check(args.library.resolve())
    if args.out:args.out.write_text(json.dumps(result,indent=2)+'\n',encoding='utf-8')
    print(json.dumps(result))
