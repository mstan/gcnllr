# SPDX-License-Identifier: MIT
"""Exercise immutable GPU texture producers with the real memory owner.

Uses synthetic retail FIFO, actual rendered pixels and independently encoded
tiled bytes. Guest CPU generation, title boot and runtime speed are separate.
"""
from __future__ import annotations
import argparse
import ctypes as c
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
from common import ROOT,digest,environment,write_json
from check_native_services import Api,Config,Status,OwnedCopy,BP,WRITE,EPOCH,OWN,ACCESS,RETIRE


class Rows(c.Structure):
    _fields_=[('offset',c.c_uint32),('row_bytes',c.c_uint32),('rows',c.c_uint32),('stride',c.c_uint32)]
class Copy(c.Structure):
    _fields_=[('token',c.c_uint64),('generation',c.c_uint64),('destination',Rows)]
MAT=c.CFUNCTYPE(c.c_bool,c.c_void_p,c.POINTER(Copy))
REL=c.CFUNCTYPE(None,c.c_void_p,c.POINTER(Copy))
class ManagerConfig(c.Structure):
    _fields_=[('memory_size',c.c_uint32),('page_size',c.c_uint32),('capacity',c.c_uint32),
              ('pages',c.POINTER(c.c_uint8)),('page_count',c.c_uint32),('materialize',MAT),('release',REL),('user',c.c_void_p)]
class ManagerStats(c.Structure):
    _fields_=[(n,c.c_uint64) for n in ('publications','materializations','discards','evictions','failures','reentrant')]+[('owned',c.c_uint32)]


def manager_api(path):
    dll=c.CDLL(str(path))
    signatures={
        'create':(c.c_void_p,[c.POINTER(ManagerConfig)]),
        'publish':(c.c_bool,[c.c_void_p,c.c_uint64,c.POINTER(Rows),c.POINTER(c.c_uint64)]),
        'prepare_read':(c.c_bool,[c.c_void_p,c.c_uint32,c.c_uint32]),
        'complete':(c.c_bool,[c.c_void_p,c.c_uint64]),
        'prepare_write':(c.c_bool,[c.c_void_p,c.c_uint32,c.c_uint32,c.c_bool]),
        'pending':(c.c_bool,[c.c_void_p,c.c_uint32,c.c_uint32]),
        'flush':(c.c_bool,[c.c_void_p]),'destroy':(c.c_bool,[c.c_void_p]),
        'stats':(ManagerStats,[c.c_void_p])}
    for name,(result,args) in signatures.items():
        fn=getattr(dll,'gcn_resident_memory_'+name);fn.restype=result;fn.argtypes=args
        setattr(dll,name,fn)
    optional={
        'publish_slices':(c.c_bool,[c.c_void_p,c.c_uint64,c.POINTER(Rows),c.POINTER(c.c_uint64)]),
        'next_span':(c.c_bool,[c.c_void_p,c.c_uint64,c.c_uint32,c.c_uint32,c.POINTER(c.c_uint32),c.POINTER(c.c_uint32)])}
    for name,(result,args) in optional.items():
        if hasattr(dll,'gcn_resident_memory_'+name):
            fn=getattr(dll,'gcn_resident_memory_'+name);fn.restype=result;fn.argtypes=args;setattr(dll,name,fn)
    return dll


def i8_luma(red,green,blue):
    """Independent integer copy equation; EFB channels are already bytes."""
    return (66*red+129*green+25*blue+128)//256+16


def texture_scale(current,size):
    if not 1<=size<=65536:raise ValueError('Texture-coordinate scale outside BP field')
    return (current&0xff0000)|(size-1)


def copy_trigger(fmt,*,intensity=True):
    if fmt in (0,1):return (fmt*2<<3)|((1<<15)|(1<<16) if intensity else 0)
    # GXSetTexCopyDst(Z16): real format 0xB rotates to hardware target 7.
    # The caller must select the Z24 EFB source with BP43=3.
    return {4:8<<3,6:12<<3,0x13:7<<3}[fmt]


def copy_geometry(fmt,width,height,stride=None):
    """Guest tile geometry; no shader, provider or materialized input used."""
    tw,th,tile_bytes={0:(8,8,32),1:(8,4,32),4:(4,4,32),6:(4,4,64),0x13:(4,4,32)}[fmt]
    row_bytes=((width+tw-1)//tw)*tile_bytes
    return row_bytes,(height+th-1)//th,stride if stride is not None else row_bytes


def expected_i4_tiles(width,height,pixel):
    """Independent 8x8 nibble traversal and maintained intensity quantization."""
    result=bytearray()
    for ty in range(0,height,8):
        for tx in range(0,width,8):
            for y in range(8):
                for x in range(0,8,2):
                    nibbles=[]
                    for dx in (0,1):
                        r,g,b,_=pixel(min(tx+x+dx,width-1),min(ty+y,height-1))
                        nibbles.append(min(15,(i8_luma(r,g,b)*16)//255))
                    result.append((nibbles[0]<<4)|nibbles[1])
    return bytes(result)


def expected_z16_tiles(width,height,depth):
    """Current Z16 packed bytes, independently selected from input Z24."""
    result=bytearray()
    for ty in range(0,height,4):
        for tx in range(0,width,4):
            for y in range(4):
                for x in range(4):
                    z=depth(min(tx+x,width-1),min(ty+y,height-1))
                    result.extend(((z>>8)&255,(z>>16)&255))
    return bytes(result)


def decode_rgb565(value):
    r,g,b=(value>>11)&31,(value>>5)&63,value&31
    return 0xff000000|((r<<3)|(r>>2))<<16|((g<<2)|(g>>4))<<8|((b<<3)|(b>>2))


def expected_tiles(fmt,width,height,pixel):
    """Independent GX tile traversal and AR/GB plane packing."""
    assert fmt in (1,4,6),'Only exact I8/RGB565/RGBA8 views are qualified here'
    tw=8 if fmt==1 else 4;th=4;tile_bytes=64 if fmt==6 else 32
    result=bytearray()
    for ty in range(0,height,th):
        for tx in range(0,width,tw):
            tile=bytearray(tile_bytes)
            for y in range(th):
                for x in range(tw):
                    r,g,b,a=pixel(min(tx+x,width-1),min(ty+y,height-1));i=y*tw+x
                    if fmt==1:
                        tile[i]=i8_luma(r,g,b)
                    elif fmt==4:
                        value=((r>>3)<<11)|((g>>2)<<5)|(b>>3)
                        tile[2*i:2*i+2]=value.to_bytes(2,'big')
                    else:
                        tile[2*i:2*i+2]=bytes((a,r));tile[32+2*i:34+2*i]=bytes((g,b))
            result.extend(tile)
    return bytes(result)


def worker(library,manager_path,out):
    os.environ.update(environment(out/'env'))
    os.environ['SDL_VIDEO_WINDOW_ACTIVATE_WHEN_SHOWN']='0'
    os.environ['GCNLLR_GPU_VALIDATE']='1'
    directory=os.add_dll_directory(str(library.parent)) if os.name=='nt' else None
    dll=c.CDLL(str(library));dll.gcnllr_native_gx_get_api.argtypes=[c.c_uint32]
    dll.gcnllr_native_gx_get_api.restype=c.POINTER(Api)
    abi=int(re.search(r'^#define GCNLLR_NATIVE_GX_ABI (\d+)u',(ROOT/'third_party/lle/runtime/include/gcnllr/native_gx.h').read_text(),re.M)[1])
    pointer=dll.gcnllr_native_gx_get_api(abi)
    if not pointer:raise RuntimeError('Rebuild the native GX provider for its current ABI')
    api=pointer.contents;mapi=manager_api(manager_path)
    (out/'data').mkdir();(out/'cache').mkdir()
    mem=(c.c_uint8*(24*1024*1024))();pages=(c.c_uint8*(len(mem)//4096))()
    manager=None;owned={};history=[];writes=[];errors=[];stream=[];bp_values={};reject=False
    publication_hook=[None]
    @MAT
    def materialize(user,pointer):return bool(api.materialize(pointer.contents.token))
    @REL
    def release(user,pointer):
        token=pointer.contents.token;api.release(token);owned.pop(token,None)
    mc=ManagerConfig(len(mem),4096,2,pages,len(pages),materialize,release,None)
    manager=mapi.create(c.byref(mc));assert manager
    @BP
    def bp(user,reg,value):
        if reg==0x45:history.append(('finish',len(writes)))
    @WRITE
    def write(user,address,source,size,flags,width,height,stride):
        if reject:return 0
        if flags!=2 or width or height or stride or address+size>len(mem):
            errors.append(('write geometry',address,size,flags,width,height,stride));return 0
        c.memmove(c.addressof(mem)+address,source,size);writes.append((address,size));return 1
    @OWN
    def own(user,pointer):
        item=OwnedCopy.from_buffer_copy(pointer.contents)
        if item.flags:errors.append('unexpected display producer');return 0
        if publication_hook[0]:
            action=publication_hook[0];publication_hook[0]=None;action()
        rows=Rows(item.address,item.row_bytes,item.rows,item.stride)
        result=mapi.publish(manager,item.token,c.byref(rows),None)
        if result:owned[item.token]=item;history.append(('owned',item.token))
        return result
    @ACCESS
    def pending(user,address,size):return mapi.pending(manager,address&0x1fffffff,size)
    @ACCESS
    def prepare(user,address,size):return mapi.prepare_read(manager,address&0x1fffffff,size)
    @RETIRE
    def retire(user,token):return mapi.complete(manager,token)
    config=Config(abi,b'GameCube owned texture contract',str(out/'data').encode(),str(out/'cache').encode(),
        1,mem,len(mem),None,bp,write,EPOCH(),EPOCH(),own,pending,prepare,retire)
    assert api.start(c.byref(config))
    def send(raw):
        raw+=bytes((-len(raw))%32);stream.append(raw)
        source=(c.c_uint8*len(raw)).from_buffer_copy(raw)
        if not api.fifo(source,len(raw)) or not api.drain():raise RuntimeError('Retail FIFO rejected')
    def regs(pairs):
        # This fixture uses full-mask BP writes. Retain scale control bits.
        pairs=list(pairs);bp_values.update(pairs)
        send(b''.join(b'\x61'+struct.pack('>I',reg<<24|value) for reg,value in pairs))
    def cp(reg,value):return b'\x08'+bytes([reg])+struct.pack('>I',value)
    def xf(reg,values):return b'\x10'+struct.pack('>I',((len(values)//4-1)<<16)|reg)+values
    def f(values):return struct.pack('>'+'f'*len(values),*values)
    def quad(x0,y0,x1,y1,color):
        raw=b'\x80\0\4'
        for x,y in ((x0,y0),(x1,y0),(x1,y1),(x0,y1)):raw+=f([x,y,.5])+bytes(color)
        return raw
    def state():
        s=Status();api.status(c.byref(s));return s
    def pixel(x,y):
        value=c.c_uint32();assert api.peek(0,x,y,c.byref(value));return value.value
    def untextured():regs([(0,0x10),(0x28,0),(0xc0,10|(15<<4)|(15<<8)|(15<<12)|(1<<19)),
                           (0xc1,(5<<4)|(7<<7)|(7<<10)|(7<<13)|(1<<19))])
    def solid(color):untextured();send(quad(-1,-1,1,1,color))
    def copy_to(address,fmt=6,stride=None,width=16,height=8,*,intensity=True,source=(0,0)):
        geometry=copy_geometry(fmt,width,height,stride)
        trigger=copy_trigger(fmt,intensity=intensity)
        regs([(0x49,(source[1]<<10)|source[0]),(0x4a,((height-1)<<10)|(width-1)),
              (0x4b,address>>5),(0x4d,geometry[2]>>5),(0x52,trigger),(0x45,2)])
        return geometry
    def sample(address,fmt=6,width=16,height=8,bind=True,*,uv=(.25,.25),alpha=False):
        # Constant 2x4 texgen selects an interior source texel. TEXA=9 in
        # the RGB combiner observes source alpha even with an RGB8 EFB.
        regs([(0x30,texture_scale(bp_values.get(0x30,0),width)),
              (0x31,texture_scale(bp_values.get(0x31,0),height))])
        send(xf(120,f([0,0,0,uv[0],0,0,0,uv[1]])))
        if bind:regs([(0x88,(fmt<<20)|((height-1)<<10)|(width-1)),(0x94,address>>5)])
        regs([(0,0x11),(0x28,1<<6),(0xc0,(9 if alpha else 8)|(15<<4)|(15<<8)|(15<<12)|(1<<19)),
              (0xc1,(4<<4)|(7<<7)|(7<<10)|(7<<13)|(1<<19))])
        send(quad(-1,-1,1,1,(255,255,255,255)));regs([(0x45,2)])
        return pixel(4,2)
    def check_bytes(address,row_bytes,rows,stride,expected):
        for row in range(rows):
            at=address+row*stride
            actual=bytes(mem[at:at+row_bytes]);wanted=expected[row*row_bytes:(row+1)*row_bytes]
            assert actual==wanted,(hex(address),row,actual.hex(),wanted.hex())
            assert bytes(mem[at+row_bytes:at+stride])==b'\xa5'*(stride-row_bytes),'padding changed'
    report={'scope':'Synthetic rendered retail FIFO plus actual owner manager; no title or speed claim',
            'library':str(library),'sha256':digest(library),'manager_sha256':digest(manager_path),
            'fixture_sha256':digest(Path(__file__)),'abi':abi,'cases':[],'result':'incomplete'}
    try:
        setup=cp(0x50,(1<<9)|(1<<13))+cp(0x60,0)+cp(0x70,1|(4<<1)|(5<<14))+cp(0x80,0)+cp(0x90,0)
        setup+=xf(0,f([1,0,0,0,0,1,0,0,0,0,1,0]))+xf(0x1018,struct.pack('>I',30<<6))
        setup+=xf(120,f([0,0,0,.25,0,0,0,.25]))+xf(0x101a,f([8,-4,16777215,350,346,16777215]))
        setup+=xf(0x1020,f([1,0,1,0,-1,0])+struct.pack('>I',1))
        for reg,value in ((0x1009,1),(0x100e,1),(0x1010,1),(0x103f,1),(0x1040,1<<2)):
            setup+=xf(reg,struct.pack('>I',value))
        send(setup);regs([(0x20,(342<<12)|342),(0x21,(981<<12)|821),(0x59,171|(171<<10)),
            (0x40,0),(0x41,0x18),(0x43,0),(0xf3,0x3f0000),(0xf6,4),(0xf7,14),
            (0x80,0),(0x84,0),(0x30,7),(0x31,3)])
        colors=[(255,0,0,255),(0,255,0,255),(0,0,255,255),(255,255,255,255)]
        # An RGB8 EFB reports opaque alpha while still using fragment alpha
        # for transparency. Dst-alpha writes are ineffective in this format.
        solid((0,0,255,255));regs([(0x42,0x120),(0x41,0x19|(5<<5)|(4<<8))])
        solid((255,0,0,128))
        assert pixel(4,2)==0xff80007f,('RGB8 source-alpha blend',hex(pixel(4,2)))
        regs([(0x41,0x19|(6<<8))]);solid((255,0,0,128))
        assert pixel(4,2)==0xffff0000,('RGB8 destination alpha must be one',hex(pixel(4,2)))
        regs([(0x42,0),(0x41,0x18)])
        report['rgb8_source_and_destination_alpha']=True
        def pattern():
            untextured()
            send(b''.join(quad(*bounds,color) for bounds,color in zip(
                [(-1,0,0,1),(0,0,1,1),(-1,-1,0,0),(0,-1,1,0)],colors)))
            for (x,y),color in zip(((4,2),(12,2),(4,6),(12,6)),colors):
                assert pixel(x,y)==(color[3]<<24|color[0]<<16|color[1]<<8|color[2])
        def color_at(x,y):return colors[(2 if y>=4 else 0)+(1 if x>=8 else 0)]
        # Qualify every admitted direct view, and exact nonuniform tiled bytes.
        for fmt in (4,6):
            address=0x400000+fmt*0x1000;pattern();c.memset(c.addressof(mem)+address,0xa5,2048)
            before=len(writes);geometry=copy_to(address,fmt)
            assert len(writes)==before and bytes(mem[address:address+geometry[0]*geometry[1]])==b'\xa5'*(geometry[0]*geometry[1])
            hits=state().resident_texture_hits;color=sample(address,fmt)
            token=next(iter(owned))
            assert api.present_copy(token,16,8,32)==0,'Texture token became an XFB'
            assert state().resident_texture_hits>hits and len(writes)==before,'GPU sampling downloaded producer'
            if fmt==4:
                # Reuse the actual nonuniform producer/sample FIFO to qualify
                # the production host fault observer against this real GPU.
                (out/'fault-prefix.bin').write_bytes(b''.join(stream))
            expected_color=0xffff0000
            assert color==expected_color,(fmt,hex(color),hex(expected_color))
            assert prepare(None,address,1) and not owned
            expected=expected_tiles(fmt,16,8,color_at);check_bytes(address,*geometry,expected)
            decoded_color=sample(address,fmt)
            assert decoded_color==color,('GPU view differs from materialized view',fmt,hex(color),hex(decoded_color))
            print(json.dumps({'format':fmt,'direct':hex(color),'decoded':hex(decoded_color)}),flush=True)
            report['cases'].append({'format':fmt,'direct_gpu_sample':True,'exact_tiles_sha256':__import__('hashlib').sha256(expected).hexdigest()})
        # A CPU read retires the hint; a later raw write with NO rebind changes
        # the next draw. Existing bindings must not preserve the old producer.
        black=expected_tiles(6,16,8,lambda x,y:(0,0,0,255))
        c.memmove(c.addressof(mem)+address,black,len(black))
        assert sample(address,bind=False)==0xff000000
        report['cpu_overwrite_without_rebind']=True
        # Primary colors cannot detect a retained unquantized RGB565 surface.
        # These values exercise both discarded low bits and bit replication.
        for fmt in (4,6):
            for source in ((57,130,229,255),(7,3,7,255),(8,4,8,255),(248,252,248,255),(247,251,247,255)):
                solid(source);copy_to(address,fmt)
                expected=source if fmt==6 else tuple(
                    ((v>>shift)<<shift)|((v>>shift)>>(8-2*shift))
                    for v,shift in zip(source[:3],(3,2,3)))+(255,)
                expected_pixel=expected[3]<<24|expected[0]<<16|expected[1]<<8|expected[2]
                direct=sample(address,fmt)
                assert direct==expected_pixel,('copy format quantization',fmt,source,hex(direct),hex(expected_pixel))
                assert prepare(None,address,1)
                assert sample(address,fmt)==direct
                geometry=(128,2,128) if fmt==4 else (256,2,256)
                check_bytes(address,*geometry,expected_tiles(fmt,16,8,lambda x,y:source))
        report['nonprimary_copy_quantization']=True
        # RGBA8's first AR plane is white when reinterpreted as I8. It is not
        # a red GPU surface; this must observe bytes before any cache/hash hit.
        solid(colors[0]);copy_to(address)
        observations=len(writes);incompatible=state().resident_texture_incompatible
        assert sample(address,1,8,4)==0xffffffff
        assert len(writes)>observations and state().resident_texture_incompatible>incompatible
        report['incompatible_view_materialized']=True
        # Stride padding remains untouched and cannot be sampled as dense RAM.
        pattern();strided=0x470000;c.memset(c.addressof(mem)+strided,0xa5,768)
        geometry=copy_to(strided,6,288)
        assert prepare(None,strided+256,32) and owned,'padding-only read retired producer'
        assert prepare(None,strided+288,1);check_bytes(strided,*geometry,expected_tiles(6,16,8,color_at))
        report['strided_rows_and_padding']=True
        # A complete same-address replacement discards the predecessor without
        # reading it. Partial overlaps must preserve the older neighbors.
        a,b,d=0x480000,0x490000,0x4a0000
        # The GPU has already submitted the next same-address generation when
        # its publication reaches the owner. An observation in that gap must
        # still read the preceding immutable red target, not the new blue one.
        solid(colors[0]);copy_to(a);gap=[]
        def observe_previous():gap.append((bool(prepare(None,a,1)),bytes(mem[a:a+64])))
        publication_hook[0]=observe_previous
        solid(colors[2]);copy_to(a)
        assert gap==[(True,bytes([255,255])*16+bytes(32))]
        assert prepare(None,a,1) and bytes(mem[a:a+64])==bytes([255,0])*16+bytes([0,255])*16
        report['previous_generation_observed_after_next_gpu_submission']=True
        solid(colors[0]);copy_to(a);first=list(owned)[0];before=mapi.stats(manager)
        solid(colors[2]);copy_to(a);assert first not in owned
        after=mapi.stats(manager);assert after.discards==before.discards+1 and after.materializations==before.materializations
        assert sample(a)==0xff0000ff
        solid(colors[0]);copy_to(a+32)
        assert mapi.stats(manager).materializations==after.materializations+1
        assert bytes(mem[a:a+32])==bytes([255,0])*16,'partial replacement lost blue AR neighbors'
        assert mapi.flush(manager)
        report['full_replacement_discard_and_partial_overlap']=True
        # Capacity two makes publication evict/read an older captured target
        # while the FIFO worker is awaiting this very owner callback.
        solid(colors[0]);copy_to(a);solid(colors[2]);copy_to(b);before=mapi.stats(manager)
        solid(colors[3]);copy_to(d);after=mapi.stats(manager)
        assert after.evictions==before.evictions+1 and after.materializations==before.materializations+1
        assert bytes(mem[a:a+64])==bytes([255,255])*16+bytes(32)
        assert sample(b)==0xff0000ff and sample(d)==0xffffffff
        report['blocked_publisher_eviction_completed']=True
        assert mapi.flush(manager)
        # Explicit valid identity copy filter; reset zero taps are not identity.
        regs([(0x53,(21<<12)|(22<<18)),(0x54,21)])
        # I8 has 8x4 byte tiles. These four non-primary colors vary inside
        # every tile, so exact bytes exercise both row order and tile order.
        i8_colors=((33,127,201,255),(250,129,59,255),(57,130,229,255),(7,3,7,255))
        def i8_source(x,y):return i8_colors[(x//4+2*(y//2))%4]
        def i8_pattern():
            untextured()
            send(b''.join(quad(-1+cx*.5,1-(cy+1)*.5,-1+(cx+1)*.5,1-cy*.5,
                             i8_colors[(cx+2*cy)%4]) for cy in range(4) for cx in range(4)))
            for cy in range(4):
                for cx in range(4):
                    source=i8_colors[(cx+2*cy)%4]
                    expected_pixel=0xff000000|source[0]<<16|source[1]<<8|source[2]
                    assert pixel(cx*4+2,cy*2+1)==expected_pixel,('I8 source EFB',cx,cy)
        sample_cells=((0,0),(1,0),(0,1),(1,1),(3,3))
        def i8_samples(address,*,bind=True):
            values=[]
            for cx,cy in sample_cells:
                uv=((cx+.5)/4,(cy+.5)/4)
                value=i8_luma(*i8_colors[(cx+2*cy)%4][:3]);expected=0xff000000|value*0x010101
                rgb=sample(address,1,bind=bind,uv=uv)
                texa=sample(address,1,bind=bind,uv=uv,alpha=True)
                assert rgb==expected and texa==expected,('I8 RGB/TEXA',cx,cy,hex(rgb),hex(texa),hex(expected))
                values.append({'cell':[cx,cy],'expected':value,'rgb':hex(rgb),'texa_rgb':hex(texa)})
            return values
        i8_address=0x4b0000;i8_pattern();c.memset(c.addressof(mem)+i8_address,0xa5,512)
        before=len(writes);history_begin=len(history);geometry=copy_to(i8_address,1)
        token=next(iter(owned))
        assert history[history_begin:]==[('owned',token),('finish',before)],'I8 publication is not before PE'
        assert bytes(mem[i8_address:i8_address+128])==b'\xa5'*128 and len(writes)==before
        hits=state().resident_texture_hits;direct=i8_samples(i8_address)
        assert state().resident_texture_hits>hits and len(writes)==before and owned,'I8 direct view materialized'
        assert prepare(None,i8_address+63,2) and not owned
        expected=expected_tiles(1,16,8,i8_source);check_bytes(i8_address,*geometry,expected)
        (out/'i8-nonuniform-expected.bin').write_bytes(expected)
        (out/'i8-nonuniform-actual.bin').write_bytes(bytes(mem[i8_address:i8_address+128]))
        decoded=i8_samples(i8_address)
        assert decoded==direct,'I8 direct and real-memory decode differ'
        report['i8_nonuniform']={'trigger':hex(copy_trigger(1)),'publication_before_pe':True,
            'direct_and_decoded_samples':direct,'exact_tiles_sha256':__import__('hashlib').sha256(expected).hexdigest()}
        # Retire an actively bound pending I8 generation by a real complete
        # CPU overwrite. The next draw keeps the same address/format binding.
        i8_pattern();copy_to(i8_address,1);assert sample(i8_address,1,uv=(.125,.125))==0xff6c6c6c
        before=len(writes);old=mapi.stats(manager)
        assert mapi.prepare_write(manager,i8_address,128,True) and not owned
        replacement=bytes([173])*128;c.memmove(c.addressof(mem)+i8_address,replacement,len(replacement))
        assert mapi.stats(manager).discards==old.discards+1 and len(writes)==before
        assert sample(i8_address,1,bind=False)==0xffadadad
        assert sample(i8_address,1,bind=False,alpha=True)==0xffadadad
        report['i8_cpu_complete_overwrite_without_rebind']=True
        # CTF_R8 selects red; I8 when reading those already-converted copy
        # bytes replicates that channel without running the copy luma matrix.
        raw_address=0x4c0000;solid(i8_colors[0]);c.memset(c.addressof(mem)+raw_address,0xa5,512)
        geometry=copy_to(raw_address,1,intensity=False);before=len(writes)
        incompatible=state().resident_texture_incompatible;hits=state().resident_texture_hits
        assert sample(raw_address,1)==0xff212121
        assert sample(raw_address,1,alpha=True)==0xff212121
        assert len(writes)==before and owned and state().resident_texture_incompatible==incompatible
        assert state().resident_texture_hits>hits,'CTF_R8 did not bind its scalar GPU view'

        # The same producer can be viewed as a CI8 texture. Reload the very
        # same TMEM slot with a different palette, then reinterpret its bits.
        palette_address=0x4c0200;palette_slot=3
        def load_ci8_palette(word,lines=16):
            data=bytearray(512)
            struct.pack_into('>H',data,33*2,word)
            c.memmove(c.addressof(mem)+palette_address,bytes(data),len(data))
            regs([(0x64,palette_address>>5),(0x65,(lines<<10)|palette_slot),
                  (0x98,(1<<10)|palette_slot)])
        load_ci8_palette(0x07e0)
        assert sample(raw_address,9)==0xff00ff00
        assert sample(raw_address,9,bind=False)==0xff00ff00
        load_ci8_palette(0x001f)
        assert sample(raw_address,9,bind=False)==0xff0000ff
        regs([(0x98,palette_slot)])
        assert sample(raw_address,9,bind=False)==0xff1f1f1f
        assert sample(raw_address,9,bind=False,alpha=True)==0xff000000
        load_ci8_palette(0x001f,lines=2)
        assert sample(raw_address,9,bind=False)==0xff000000
        assert sample(raw_address,9,bind=False,alpha=True)==0xff000000
        assert len(writes)==before and owned and bytes(mem[raw_address:raw_address+128])==b'\xa5'*128

        # A real CPU observer still sees the original tiled index bytes.
        assert prepare(None,raw_address+63,2) and not owned
        check_bytes(raw_address,*geometry,bytes([33])*128)
        load_ci8_palette(0x07e0)
        assert sample(raw_address,9)==0xff00ff00
        assert sample(raw_address,1,alpha=True)==0xff212121
        report['ctf_r8_i8_ci8_views']={
            'resident_without_materialization':True,'palette_reload':True,
            'palette_format_view':True,'short_palette_transparent':True,
            'exact_tiled_cpu_observation':True}
        # Explicit identity filter and ordinary color EFB source. The new
        # format pairs must not rely on the reset tap state or previous test.
        regs([(0x53,(21<<12)|(22<<18)),(0x54,21),(0x40,0),(0x43,0)])
        assert mapi.flush(manager)
        # Every adjacent I4 texel differs: reversed high/low nibble order is
        # observable, as are the second 8x8 tile and the lower half of each.
        i4_colors=((0,0,0,255),(64,64,64,255),(128,128,128,255),(224,224,224,255))
        def i4_source(x,y):return i4_colors[(x+2*(y//4))%4]
        def i4_pattern():
            untextured()
            send(b''.join(quad(-1+x/8,1-(cy+1),-1+(x+1)/8,1-cy,
                             i4_colors[(x+2*cy)%4]) for cy in range(2) for x in range(16)))
            for x,y in ((0,1),(1,1),(2,1),(3,1),(8,5),(9,5),(15,5)):
                color=i4_source(x,y)
                assert pixel(x,y)==0xff000000|color[0]*0x010101,('I4 source EFB',x,y)
        i4_points=((0,1),(1,1),(2,1),(3,1),(8,5),(9,5),(15,5))
        def i4_samples(address,*,bind=True):
            values=[]
            for x,y in i4_points:
                source=i4_source(x,y);n=min(15,(i8_luma(*source[:3])*16)//255)
                expected=0xff000000|(n*17)*0x010101;uv=((x+.5)/16,(y+.5)/8)
                rgb=sample(address,0,bind=bind,uv=uv)
                texa=sample(address,0,bind=bind,uv=uv,alpha=True)
                assert rgb==expected and texa==expected,('I4 RGB/TEXA',x,y,hex(rgb),hex(texa),hex(expected))
                values.append({'texel':[x,y],'nibble':n,'rgb':hex(rgb),'texa_rgb':hex(texa)})
            return values
        i4_address=0x4d0000;i4_pattern();c.memset(c.addressof(mem)+i4_address,0xa5,512)
        before=len(writes);history_begin=len(history);geometry=copy_to(i4_address,0)
        token=next(iter(owned));item=owned[token]
        assert (item.row_bytes,item.rows,item.stride)==geometry==(64,1,64)
        assert history[history_begin:]==[('owned',token),('finish',before)]
        hits=state().resident_texture_hits;direct=i4_samples(i4_address)
        assert state().resident_texture_hits>hits and len(writes)==before and owned,'I4 direct view materialized'
        assert bytes(mem[i4_address:i4_address+64])==b'\xa5'*64
        assert prepare(None,i4_address+31,2) and not owned
        expected_i4=expected_i4_tiles(16,8,i4_source);check_bytes(i4_address,*geometry,expected_i4)
        (out/'i4-nonuniform-expected.bin').write_bytes(expected_i4)
        (out/'i4-nonuniform-actual.bin').write_bytes(bytes(mem[i4_address:i4_address+64]))
        assert i4_samples(i4_address)==direct,'I4 direct and real-memory decode differ'
        report['i4_nonuniform']={'trigger':hex(copy_trigger(0)),'direct_and_decoded_samples':direct,
            'exact_tiles_sha256':__import__('hashlib').sha256(expected_i4).hexdigest()}
        # A complete CPU overwrite retires the bound producer, including both
        # nibbles. No image rebind may resurrect the old GPU generation.
        i4_pattern();copy_to(i4_address,0);sample(i4_address,0)
        before=len(writes);old=mapi.stats(manager)
        assert mapi.prepare_write(manager,i4_address,64,True) and not owned
        c.memmove(c.addressof(mem)+i4_address,bytes([0x3a])*64,64)
        assert mapi.stats(manager).discards==old.discards+1 and len(writes)==before
        for x,n in ((0,3),(1,10)):
            for alpha in (False,True):
                assert sample(i4_address,0,bind=False,uv=((x+.5)/16,.25),alpha=alpha)==0xff000000|n*17*0x010101
        report['i4_cpu_overwrite_without_rebind']=True
        # Same base with cropped dimensions, and an interior tile base, must
        # both observe actual bytes. A source crop is not a view crop: it can
        # still be admitted if its own destination layout matches exactly.
        i4_pattern();copy_to(i4_address,0);before=len(writes);hits=state().resident_texture_hits
        assert sample(i4_address,0,8,8,uv=(.5/8,1.5/8))==0xff111111
        assert len(writes)>before and not owned and state().resident_texture_hits==hits
        i4_pattern();copy_to(i4_address,0);before=len(writes);hits=state().resident_texture_hits
        assert sample(i4_address+32,0,8,8,uv=(1.5/8,5.5/8))==0xffdddddd
        assert len(writes)>before and not owned and state().resident_texture_hits==hits
        report['i4_cropped_view_and_interior_base_fallback']=True
        # Real stride gaps remain bytes owned by RAM, not by the texture.
        i4_pattern();strided_i4=0x4e0000;c.memset(c.addressof(mem)+strided_i4,0xa5,256)
        geometry=copy_to(strided_i4,0,96);before=len(writes);hits=state().resident_texture_hits
        assert sample(strided_i4,0,uv=(.5/16,1.5/8))==0xff111111
        assert len(writes)>before and not owned and state().resident_texture_hits==hits
        check_bytes(strided_i4,*geometry,expected_i4)
        report['i4_strided_fallback_preserves_padding']=True
        # A CTF_R4 copy is NOT an I4 intensity copy. Both have 8x8 nibble
        # tiles, but the selected channels differ (raw zero vs luma16).
        solid(i4_colors[0]);geometry=copy_to(i4_address,0,intensity=False)
        before=len(writes);hits=state().resident_texture_hits
        assert sample(i4_address,0)==0xff000000
        if api.capabilities&128:
            assert len(writes)==before and owned and state().resident_texture_hits>hits
            assert mapi.flush(manager)
        else:
            assert len(writes)>before and not owned and state().resident_texture_hits==hits
        check_bytes(i4_address,*geometry,bytes(64))
        report['ctf_r4_is_not_i4']=True
        if api.capabilities&128:
            # Both 8x8 I4 tiles become 4x4 IA8 tiles at the same base.
            # Expected alpha and intensity come from the independently packed
            # I4 pattern, including reordered nibbles in the second tile.
            i4_pattern();copy_to(i4_address,0)
            before=len(writes);hits=state().resident_texture_hits
            for x,y in ((0,0),(1,1),(6,2),(7,3)):
                address=(x//4)*32+((y*4)+(x%4))*2
                alpha,intensity=expected_i4[address:address+2]
                uv=((x+.5)/8,(y+.5)/4)
                assert sample(i4_address,3,8,4,uv=uv)==0xff000000|intensity*0x010101
                assert sample(i4_address,3,8,4,uv=uv,alpha=True)==0xff000000|alpha*0x010101
            assert len(writes)==before and owned and state().resident_texture_hits==hits+8
            assert mapi.flush(manager)
            check_bytes(i4_address,32,2,32,expected_i4)
            report['i4_as_ia8_shader_view_without_readback']=True
        # Draw depth with an independently chosen constant viewport depth for
        # each quadrant. A zero-range viewport avoids deriving the oracle from
        # the renderer's projection math. Ordered peeks verify the source first.
        depths=(0x123456,0xabcdef,0x5b7d39,0xe1a623)
        def depth_source(x,y):return depths[(2 if y>=4 else 0)+(1 if x>=8 else 0)]
        def depth_pattern():
            regs([(0x43,0),(0x40,0x1f)]);untextured()
            for bounds,z in zip([(-1,0,0,1),(0,0,1,1),(-1,-1,0,0),(0,-1,1,0)],depths):
                send(xf(0x101a,f([8,-4,0,350,346,z]))+quad(*bounds,(255,255,255,255)))
            observations=[]
            for x,y,z in ((4,2,depths[0]),(12,2,depths[1]),(4,6,depths[2]),(12,6,depths[3])):
                value=c.c_uint32();assert api.peek(1,x,y,c.byref(value))
                assert abs(value.value-z)<=1,('Z16 source EFB',x,y,hex(value.value),hex(z))
                observations.append({'texel':[x,y],'requested':hex(z),'actual':hex(value.value)})
            send(xf(0x101a,f([8,-4,16777215,350,346,16777215])))
            regs([(0x40,0),(0x43,3)])
            return observations
        def ia8_samples(address,*,bind=True):
            values=[]
            for x,y in ((4,2),(12,2),(4,6),(12,6)):
                z=depth_source(x,y);hi=(z>>16)&255;mid=(z>>8)&255;uv=((x+.5)/16,(y+.5)/8)
                rgb=sample(address,3,bind=bind,uv=uv);texa=sample(address,3,bind=bind,uv=uv,alpha=True)
                assert rgb==0xff000000|hi*0x010101 and texa==0xff000000|mid*0x010101,('Z16->IA8 RGB/TEXA',x,y,hex(rgb),hex(texa),hex(z))
                values.append({'texel':[x,y],'z24':hex(z),'rgb':hex(rgb),'texa_rgb':hex(texa)})
            return values
        z_address=0x4f0000;observations=depth_pattern();c.memset(c.addressof(mem)+z_address,0xa5,768)
        before=len(writes);history_begin=len(history);geometry=copy_to(z_address,0x13)
        token=next(iter(owned));item=owned[token]
        assert (item.row_bytes,item.rows,item.stride)==geometry==(128,2,128)
        assert history[history_begin:]==[('owned',token),('finish',before)]
        regs([(0x43,0)]);hits=state().resident_texture_hits;direct=ia8_samples(z_address)
        assert state().resident_texture_hits>hits and len(writes)==before and owned,'Z16->IA8 direct view materialized'
        assert bytes(mem[z_address:z_address+256])==b'\xa5'*256
        assert prepare(None,z_address+127,2) and not owned
        expected_z=expected_z16_tiles(16,8,depth_source);check_bytes(z_address,*geometry,expected_z)
        (out/'z16-nonuniform-expected.bin').write_bytes(expected_z)
        (out/'z16-nonuniform-actual.bin').write_bytes(bytes(mem[z_address:z_address+256]))
        assert ia8_samples(z_address)==direct,'Z16->IA8 direct and real-memory decode differ'
        report['z16_as_ia8_nonuniform']={'trigger':hex(copy_trigger(0x13)),'source_depth_peeks':observations,
            'direct_and_decoded_samples':direct,'exact_tiles_sha256':__import__('hashlib').sha256(expected_z).hexdigest()}
        # Preserve exact IA8 alpha/intensity after CPU writes without a rebind.
        depth_pattern();copy_to(z_address,0x13);regs([(0x43,0)]);sample(z_address,3)
        before=len(writes);old=mapi.stats(manager)
        assert mapi.prepare_write(manager,z_address,256,True) and not owned
        c.memmove(c.addressof(mem)+z_address,bytes((0x59,0xa6))*128,256)
        assert mapi.stats(manager).discards==old.discards+1 and len(writes)==before
        assert sample(z_address,3,bind=False)==0xffa6a6a6
        assert sample(z_address,3,bind=False,alpha=True)==0xff595959
        report['z16_as_ia8_cpu_overwrite_without_rebind']=True
        # The explicit Z16/IA8 pair does not license arbitrary 16-bit views.
        depth_pattern();copy_to(z_address,0x13);regs([(0x43,0)])
        before=len(writes);hits=state().resident_texture_hits
        assert sample(z_address,4,uv=(4.5/16,2.5/8))==decode_rgb565(0x3412)
        assert len(writes)>before and not owned and state().resident_texture_hits==hits
        check_bytes(z_address,*geometry,expected_z)
        report['z16_as_rgb565_incompatible_fallback']=True
        # Two active tile rows and real padding: a dense request must decline.
        depth_pattern();c.memset(c.addressof(mem)+z_address,0xa5,768)
        z_geometry=copy_to(z_address,0x13,160);regs([(0x43,0)])
        before=len(writes);hits=state().resident_texture_hits
        assert sample(z_address,3,uv=(4.5/16,2.5/8))==0xff121212
        assert len(writes)>before and not owned and state().resident_texture_hits==hits
        check_bytes(z_address,*z_geometry,expected_z)
        report['z16_strided_fallback_preserves_padding']=True
        # Owner commit rejection must fail terminally and retain pending
        # ownership. It must never expose old RAM as a completed observation.
        solid(colors[0]);c.memset(c.addressof(mem)+a,0xa5,512);copy_to(a);reject=True
        assert not prepare(None,a,1) and mapi.pending(manager,a,1) and owned
        assert bytes(mem[a:a+512])==b'\xa5'*512 and state().failed
        assert mapi.stats(manager).failures==1
        report['failed_observation_retains_pending']=True
        report['manager']={name:getattr(mapi.stats(manager),name) for name,_ in ManagerStats._fields_}
        report['result']='passed';assert not errors,errors
    finally:
        # Failure is terminal. Test teardown discards only with an actual full
        # overwrite, honoring the manager's overwrite promise; no recovery is
        # claimed and these synthetic bytes contain no user data.
        if manager:
            if not mapi.flush(manager):
                assert mapi.prepare_write(manager,0,len(mem),True)
                c.memset(mem,0,len(mem))
            assert mapi.destroy(manager)
        api.stop();(out/'fifo.bin').write_bytes(b''.join(stream))
        report['fifo_sha256']=digest(out/'fifo.bin');write_json(out/'result.json',report)
        if directory:directory.close()
    print(json.dumps(report),flush=True)


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--library',type=Path,required=True);parser.add_argument('--out',type=Path,required=True)
    parser.add_argument('--worker',type=Path,help=argparse.SUPPRESS)
    args=parser.parse_args();out=args.out.resolve()
    if args.worker:worker(args.library.resolve(),args.worker.resolve(),out);return
    out.mkdir(parents=True,exist_ok=False)
    env=environment(out/'environment');env['PATH']='C:/msys64/mingw64/bin;'+env['PATH'] if os.name=='nt' else env['PATH']
    compiler=shutil.which('gcc',path=env['PATH']) or shutil.which('cc',path=env['PATH'])
    if not compiler:raise RuntimeError('A portable C11 compiler is required for the actual owner fixture')
    manager=out/('owner.dll' if os.name=='nt' else 'owner.so')
    argv=[compiler,'-std=c11','-O2','-shared',*(['-fPIC'] if os.name!='nt' else []),'-I'+str(ROOT/'include'),
          str(ROOT/'third_party/lle/runtime/src/resident_memory.c'),'-o',str(manager)]
    subprocess.run(argv,env=env,check=True)
    command=[sys.executable,str(Path(__file__).resolve()),'--library',str(args.library.resolve()),'--out',str(out),'--worker',str(manager)]
    write_json(out/'inputs.json',{'fixture':digest(Path(__file__)),'manager_source':digest(ROOT/'third_party/lle/runtime/src/resident_memory.c'),
        'manager_header':digest(ROOT/'third_party/lle/runtime/include/gcnllr/resident_memory.h'),'compiler':compiler,'compile':argv,'worker':command})
    with (out/'worker.log').open('w') as log:
        result=subprocess.run(command,env=env,stdout=log,stderr=subprocess.STDOUT)
    print((out/'worker.log').read_text(errors='replace')[-5000:],flush=True)
    raise SystemExit(result.returncode)


if __name__=='__main__':main()
