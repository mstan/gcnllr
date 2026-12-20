# SPDX-License-Identifier: MIT
"""Drive retail BP FIFO through the adapted GPU and verify real MEM1 copies."""
import argparse
import ctypes as c
import _ctypes
import json
import os
import random
import re
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
from common import digest, environment, work_root, write_json
from check_aurora import Pad

GX_ABI=int(re.search(r'^#define GCNLLR_NATIVE_GX_ABI (\d+)u',
    (Path(__file__).resolve().parents[1]/'third_party/lle/runtime/include/gcnllr/native_gx.h').read_text(),re.M)[1])

BP=c.CFUNCTYPE(None,c.c_void_p,c.c_uint32,c.c_uint32)
WRITE=c.CFUNCTYPE(c.c_int,c.c_void_p,c.c_uint32,c.POINTER(c.c_uint8),
                 c.c_uint32,c.c_uint32,c.c_uint32,c.c_uint32,c.c_uint32)
EPOCH=c.CFUNCTYPE(c.c_int,c.c_void_p,c.c_uint32,c.c_uint32,c.POINTER(c.c_uint64))
class OwnedCopy(c.Structure):
    _fields_=[('token',c.c_uint64),('address',c.c_uint32),('row_bytes',c.c_uint32),
              ('rows',c.c_uint32),('stride',c.c_uint32),('flags',c.c_uint32)]
OWN=c.CFUNCTYPE(c.c_int,c.c_void_p,c.POINTER(OwnedCopy))
ACCESS=c.CFUNCTYPE(c.c_int,c.c_void_p,c.c_uint32,c.c_uint32)
RETIRE=c.CFUNCTYPE(c.c_int,c.c_void_p,c.c_uint64)
class Config(c.Structure):
    _fields_=[("abi",c.c_uint32),("title",c.c_char_p),("data",c.c_char_p),("cache",c.c_char_p),
              ("hidden",c.c_uint32),("mem1",c.POINTER(c.c_uint8)),("mem1_size",c.c_uint32),
              ("user",c.c_void_p),("bp",BP),("write",WRITE),("epoch",EPOCH),("texture_epoch",EPOCH),
              ('own',OWN),('pending_read',ACCESS),('prepare_read',ACCESS),('retire_copy',RETIRE),
              ('resolve_memory',c.c_void_p),('locate_memory',c.c_void_p)]
class GxPointer(c.Structure):
    _fields_=[('valid',c.c_uint32),('buttons',c.c_uint32),('x',c.c_uint16),('y',c.c_uint16)]
class Status(c.Structure):
    _fields_=[("bytes",c.c_uint64),("draws",c.c_uint64),("displays",c.c_uint64),
              ("textures",c.c_uint64),("readback_ns",c.c_uint64),("failed",c.c_uint32),
              ("quit",c.c_uint32),("pad",Pad),("presents",c.c_uint64),
              ("generation_hits",c.c_uint64),("hashes",c.c_uint64),
              ("epoch_queries",c.c_uint64),("epoch_cached",c.c_uint64),
              ("verified_copy_hits",c.c_uint64),("verified_copy_misses",c.c_uint64),
              ('resident_copies',c.c_uint64),('resident_materializations',c.c_uint64),('resident_scanouts',c.c_uint64),
              ('resident_textures',c.c_uint64),('resident_texture_hits',c.c_uint64),
              ('resident_texture_materializations',c.c_uint64),('resident_texture_incompatible',c.c_uint64),
              ('pointer',GxPointer),
              ('palette_hits',c.c_uint64),('palette_misses',c.c_uint64*6),('palette_uncached',c.c_uint64),
              ('palette_conversions',c.c_uint64),('palette_convert_ns',c.c_uint64),('palette_create_ns',c.c_uint64),
              ('static_texture_hits',c.c_uint64),('static_texture_misses',c.c_uint64*6),
              *((name,c.c_uint64) for name in (
                  'static_texture_uncached','static_texture_creates','static_texture_create_ns',
                  'dynamic_palette_conversions','texture_upload_bytes','eager_texture_copies','owned_texture_copies',
                  'copy_resolve_ns','copy_segment_ns','copy_wait_ns','copy_encode_ns','copy_write_ns',
                  'owned_copy_capture_ns','reinterpret_count','reinterpret_ns','render_cpu_ns','fifo_cpu_ns',
                  'compile_cpu_ns','cache_writer_cpu_ns','blob_writer_cpu_ns','resource_compares',
                  'resource_compare_bytes','resource_skipped_bytes','resource_verified','resource_refreshes'))]
START=c.CFUNCTYPE(c.c_int,c.POINTER(Config))
FIFO=c.CFUNCTYPE(c.c_int,c.POINTER(c.c_uint8),c.c_uint32)
DRAIN=c.CFUNCTYPE(c.c_int)
STATUS=c.CFUNCTYPE(None,c.POINTER(Status))
PEEK=c.CFUNCTYPE(c.c_int,c.c_uint32,c.c_uint16,c.c_uint16,c.POINTER(c.c_uint32))
STOP=c.CFUNCTYPE(None)
PRESENT=c.CFUNCTYPE(c.c_int,c.POINTER(c.c_uint8),c.c_uint32,c.c_uint32,c.c_uint32)
MATERIALIZE=c.CFUNCTYPE(c.c_int,c.c_uint64)
RELEASE=c.CFUNCTYPE(None,c.c_uint64)
PRESENT_COPY=c.CFUNCTYPE(c.c_int,c.c_uint64,c.c_uint32,c.c_uint32,c.c_uint32)
class ScanoutSpan(c.Structure):
    _fields_=[('token',c.c_uint64),('source_offset',c.c_uint32),('destination_offset',c.c_uint32),('size',c.c_uint32)]
PRESENT_SPANS=c.CFUNCTYPE(c.c_int,c.POINTER(ScanoutSpan),c.c_uint32,c.c_uint32,c.c_uint32)
class Api(c.Structure):
    _fields_=[("abi",c.c_uint32),("start",START),("fifo",FIFO),("drain",DRAIN),
              ("status",STATUS),("peek",PEEK),("stop",STOP),("present",PRESENT),
              ("service",DRAIN),("capabilities",c.c_uint32),
              ('materialize',MATERIALIZE),('release',RELEASE),('present_copy',PRESENT_COPY),('present_spans',PRESENT_SPANS)]

def resident_contract(api,abi,mem,data,cache,threaded):
    """Real GPU generations, without pretending unmaterialized RAM is current."""
    if not api.capabilities&2 or not api.materialize or not api.release or not api.present_copy:
        raise RuntimeError('Resident-copy provider is incomplete')
    owned={};timeline=[];errors=[];observed=[]
    @BP
    def bp(user,reg,value):
        if reg==0x45:timeline.append('finish')
    @WRITE
    def write(user,address,source,size,flags,width,height,stride):
        if address+size>len(mem) or flags!=3:return 0
        for row in range(height):
            c.memmove(c.addressof(mem)+address+row*stride,
                      c.cast(source,c.c_void_p).value+row*stride,width*2)
        observed.append(address)
        return 1
    @OWN
    def own(user,pointer):
        item=OwnedCopy.from_buffer_copy(pointer.contents)
        owned[item.token]=item;timeline.append('owned')
        return 1
    def overlapping(address,size):
        return [item for item in owned.values() if any(
            address<item.address+row*item.stride+item.row_bytes and
            item.address+row*item.stride<address+size for row in range(item.rows))]
    @ACCESS
    def pending(user,address,size):return bool(overlapping(address&0x1fffffff,size))
    @ACCESS
    def prepare(user,address,size):
        for item in overlapping(address&0x1fffffff,size):
            if not api.materialize(item.token):errors.append('materialize');return 0
            api.release(item.token);del owned[item.token]
        return 1
    config=Config(abi,b'GameCube resident graphics contract',str(data).encode(),str(cache).encode(),
                  1,mem,len(mem),None,bp,write,EPOCH(),EPOCH(),own,pending,prepare)
    if not api.start(c.byref(config)):raise RuntimeError('Resident GX start failed')
    try:
        def send(registers):
            raw=b''.join(b'\x61'+struct.pack('>I',reg<<24|value) for reg,value in registers)
            raw+=bytes((-len(raw))%32)
            source=(c.c_uint8*len(raw)).from_buffer_copy(raw)
            if not api.fifo(source,len(raw)) or not api.drain():raise RuntimeError('Resident FIFO failed')
        # Program the valid SDK middle-only filter; reset zero taps are black.
        send([(0x53,(21<<12)|(22<<18)),(0x54,21)])
        address=0x430000;width,height,stride=64,5,160
        c.memset(c.addressof(mem)+address,0xa5,stride*height)
        send([(0x49,0),(0x4A,((height-1)<<10)|(width-1)),(0x4B,address>>5),
              (0x4D,stride>>5),(0x4E,256),(0x4F,0xffff),(0x50,0),(0x51,0xffffff),
              (0x52,(1<<14)|(1<<11)),(0x45,2)])
        # The first copy precedes its red clear. The next generations retain
        # red then blue, even though all three target the same MEM1 bytes.
        send([(0x4F,0xff00),(0x50,255),(0x52,(1<<14)|(1<<11)),(0x45,2)])
        send([(0x52,1<<14),(0x45,2)])
        tokens=list(owned)
        if len(tokens)!=3 or timeline!=['owned','finish']*3 or observed:
            raise RuntimeError(f'Resident publication/PE ordering failed: {timeline} {observed}')
        if bytes(mem[address:address+stride*height])!=bytes([0xa5])*stride*height:
            raise RuntimeError('Resident publication unexpectedly materialized MEM1')
        for token,expected in ((tokens[1],0xffff0000),(tokens[2],0xff0000ff),(tokens[1],0xffff0000)):
            if api.present_copy(token,width,height,stride)!=1:raise RuntimeError('Resident scanout failed')
            value=c.c_uint32()
            if not api.peek(2,32,2,c.byref(value)) or any(abs(((value.value>>s)&255)-((expected>>s)&255))>3
                                                       for s in (0,8,16,24)):
                raise RuntimeError(f'Resident generation changed: {value.value:08x} != {expected:08x}')
        if api.present_copy(tokens[1],width-2,height,stride)!=0:
            raise RuntimeError('Mismatched resident layout was presented')
        if not api.materialize(tokens[2]):raise RuntimeError('Explicit resident observation failed')
        for row in range(height):
            if bytes(mem[address+row*stride:address+row*stride+width*2])!=bytes([41,240,41,110])*(width//2):
                raise RuntimeError('Resident observation differs from eager blue YUY2')
            if bytes(mem[address+row*stride+width*2:address+(row+1)*stride])!=bytes([0xa5])*(stride-width*2):
                raise RuntimeError('Resident observation damaged row padding')
        # Retiring a generation is explicit. A previously released token can
        # neither map bytes nor become a later scanout by address coincidence.
        for token in tokens:api.release(token)
        owned.clear()
        if api.materialize(tokens[1]) or api.present_copy(tokens[1],width,height,stride)!=0:
            raise RuntimeError('Released resident generation remained accessible')
        status=Status();api.status(c.byref(status))
        if status.failed or status.resident_copies!=3 or status.resident_materializations!=1 or status.resident_scanouts!=3:
            raise RuntimeError('Resident execution counters differ')
        # A GPU resource consumer must also request owner observation before
        # resolving raw MEM1. These YUY2 bytes are unknown opcodes that the
        # pinned parser skips; verify its resolver requested actual bytes.
        probe_address=0x440000
        c.memset(c.addressof(mem)+probe_address,0xa5,stride*height)
        send([(0x4B,probe_address>>5),(0x52,1<<14),(0x45,2)])
        if len(owned)!=1:raise RuntimeError('Missing resource-observation generation')
        raw=b'\x40'+struct.pack('>II',probe_address,32)+bytes(23)
        source=(c.c_uint8*len(raw)).from_buffer_copy(raw)
        api.fifo(source,len(raw))
        if not api.drain() or owned or probe_address not in observed or errors:
            raise RuntimeError('GPU resource resolution bypassed owner observation')
        def send_raw(raw):
            raw+=bytes((-len(raw))%32)
            source=(c.c_uint8*len(raw)).from_buffer_copy(raw)
            if not api.fifo(source,len(raw)) or not api.drain():raise RuntimeError('Resident draw FIFO failed')
        def cp(reg,value):return b'\x08'+bytes([reg])+struct.pack('>I',value)
        def xf(reg,values):return b'\x10'+struct.pack('>I',((len(values)//4-1)<<16)|reg)+values
        def floats(values):return struct.pack('>'+'f'*len(values),*values)
        # Bind and sample white I8 before a display copy replaces those same
        # bytes. No texture rebind follows the copy: cached pointers/epochs
        # must observe the new generation before hashing or decoding it.
        c.memset(c.addressof(mem)+probe_address,255,32)
        setup=cp(0x50,(1<<9)|(1<<13))+cp(0x60,0)+cp(0x70,1|(4<<1)|(5<<14))+cp(0x80,0)+cp(0x90,0)
        setup+=xf(0,floats([1,0,0,0,0,1,0,0,0,0,1,0]))
        setup+=xf(0x1018,struct.pack('>I',30<<6))+xf(120,floats([0]*8))
        setup+=xf(0x101A,floats([320,-240,16777215,662,582,16777215]))
        setup+=xf(0x1020,floats([1,0,1,0,-1,0])+struct.pack('>I',1))
        setup+=xf(0x1009,struct.pack('>I',1))+xf(0x100E,struct.pack('>I',1))+xf(0x1010,struct.pack('>I',1))
        setup+=xf(0x103F,struct.pack('>I',1))+xf(0x1040,struct.pack('>I',1<<2))
        send_raw(setup)
        send([(0x00,0x11),(0x20,(342<<12)|342),(0x21,(981<<12)|821),(0x59,171|(171<<10)),
              (0x28,1<<6),(0x30,7),(0x31,3),(0x40,0),(0x41,0x18),(0x43,0),
              (0x80,0),(0x84,0),(0x88,(1<<20)|(3<<10)|7),(0x94,probe_address>>5),
              (0xF3,0x3F0000),(0xF6,4),(0xF7,14),
              (0xC0,8|(15<<4)|(15<<8)|(15<<12)|(1<<19)),
              (0xC1,(4<<4)|(7<<7)|(7<<10)|(7<<13)|(1<<19))])
        quad=b'\x80\0\4'
        for x,y in [(-1,-1),(1,-1),(1,1),(-1,1)]:quad+=floats([x,y,.5])+bytes([255]*4)
        send_raw(quad);send([(0x45,2)])
        color=c.c_uint32()
        if not api.peek(0,320,240,c.byref(color)) or color.value!=0xffffffff:
            raise RuntimeError('Cached-pointer fixture did not first sample white')
        send([(0x4B,0x450000>>5),(0x52,(1<<14)|(1<<11)),
              (0x4B,probe_address>>5),(0x52,1<<14),(0x45,2)])
        observations_before=observed.count(probe_address)
        send_raw(quad);send([(0x45,2)])
        if observed.count(probe_address)<=observations_before or not api.peek(0,320,240,c.byref(color)) or \
                color.value!=0xff292929:
            raise RuntimeError(f'Cached texture pointer bypassed resident bytes: {color.value:08x}')
        api.status(c.byref(status))
        if status.failed:raise RuntimeError('Cached-pointer observer failed')
        return {'immutable_generations':3,'ordered_publication':True,'deferred_bytes':True,
                'materialized_exact_yuy2':True,'stride_padding_preserved':True,
                'released_tokens_rejected':True,'resident_scanouts':status.resident_scanouts,
                'resource_owner_observation':True,
                'cached_texture_pointer_observation':True,
                'threaded':threaded,'errors':errors}
    finally:
        for token in list(owned):api.release(token)
        api.stop()

def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--work-root",required=True)
    parser.add_argument("--worker",action="store_true")
    parser.add_argument("--library",type=Path,help="Check an explicitly built native GPU library")
    parser.add_argument("--threaded",action="store_true",help="The tested library translates on a concurrent FIFO worker")
    parser.add_argument('--resident',action='store_true',help='Check immutable deferred GPU copies separately')
    args=parser.parse_args()
    work=work_root(args.work_root)
    os.environ.update(environment(work))
    os.environ["SDL_WINDOW_ACTIVATE_WHEN_SHOWN"]="0"
    os.environ["GCNLLR_GPU_VALIDATE"]="1"
    if not args.worker:
        extra=(["--library",str(args.library)] if args.library else [])+(["--threaded"] if args.threaded else [])
        subprocess.run([sys.executable,__file__,"--work-root",str(work),"--worker",*extra,
                        *(['--resident'] if args.resident else [])],check=True,timeout=90)
        if not args.resident:
            subprocess.run([sys.executable,__file__,'--work-root',str(work),'--worker','--resident',*extra],
                           check=True,timeout=90)
        return
    library=args.library or Path(json.loads((work/"native-services/build.json").read_text())["library"])
    directory=os.add_dll_directory(str(library.parent))
    dll=c.CDLL(str(library))
    dll.gcnllr_native_gx_get_api.argtypes=[c.c_uint32]
    dll.gcnllr_native_gx_get_api.restype=c.POINTER(Api)
    if dll.gcnllr_native_gx_get_api(999):raise RuntimeError("Unknown native GX ABI accepted")
    if dll.gcnllr_native_gx_get_api(2):raise RuntimeError("Obsolete native GX ABI accepted")
    header=(Path(__file__).resolve().parents[1]/'third_party/lle/runtime/include/gcnllr/native_gx.h').read_text()
    abi=int(re.search(r'^#define GCNLLR_NATIVE_GX_ABI (\d+)u',header,re.M)[1])
    pointer=dll.gcnllr_native_gx_get_api(abi)
    if not pointer:raise RuntimeError(f'Library does not implement current native GX ABI {abi}; rebuild it')
    api=pointer.contents
    mem=(c.c_uint8*(24*1024*1024))()
    copies,events,timeline=[],[],[]
    @BP
    def bp(user,reg,value):
        events.append((reg,value))
        if reg==0x45:timeline.append("finish")
    @WRITE
    def copy(user,address,source,size,display,width,height,stride):
        if address+size>len(mem):return 0
        c.memmove(c.addressof(mem)+address,source,size)
        if display:
            timeline.append("copy")
            center=c.cast(c.cast(source,c.c_void_p).value+(height//2)*stride+width,c.POINTER(c.c_uint8))
            copies.append({"address":address,"width":width,"height":height,"stride":stride,
                           "sample":list(c.string_at(center,4)),"corner":list(c.string_at(source,4))})
        return 1
    data=work/"native-services/contract-test"
    data.mkdir(parents=True,exist_ok=True)
    cache=Path(tempfile.mkdtemp(prefix="cold-pipelines-",dir=data))
    if args.resident:
        result=resident_contract(api,abi,mem,data,cache,args.threaded)
        result.update(library=str(library),sha256=digest(library),abi=abi,result='passed')
        write_json(data/'resident-result.json',result)
        print(json.dumps(result),flush=True)
        return
    (data/"result.json").unlink(missing_ok=True)
    epoch_state={"value":1,"available":True}
    @EPOCH
    def epoch(user,address,size,result):
        result[0]=epoch_state["value"]
        return epoch_state["available"]
    config=Config(abi,b"GameCube graphics contract",str(data).encode(),str(cache).encode(),
                  1,mem,len(mem),None,bp,copy,EPOCH() if args.threaded else epoch,epoch)
    result=None
    try:
        print("Native GX: starting real GPU",flush=True)
        if not api.start(c.byref(config)):raise RuntimeError("Native GX initialization failed")
        print("Native GX: GPU started; sending retail BP commands",flush=True)
        def send_raw(raw,chunk_size=32):
            raw+=b"\0"*((-len(raw))%32)
            for offset in range(0,len(raw),chunk_size):
                part=raw[offset:offset+chunk_size]
                source=(c.c_uint8*len(part)).from_buffer_copy(part)
                if not api.fifo(source,len(part)):raise RuntimeError("Native retail FIFO rejected")
            if not api.drain():raise RuntimeError("Native retail FIFO drain rejected")
        def send(registers,chunk_size=32):
            send_raw(b"".join(b"\x61"+struct.pack(">I",reg<<24|value) for reg,value in registers),chunk_size)
        # The color expectations below use explicit valid identity filtering.
        send([(0x53,(21<<12)|(22<<18)),(0x54,21)])
        send([(0x49,0),(0x4A,((480-1)<<10)|(640-1)),(0x4B,0x100000>>5),
              (0x4D,1280>>5),(0x4E,256),(0x4F,0xFFFF),(0x50,0),(0x51,0xFFFFFF)])
        send([(0x52,(1<<14)|(1<<11)),(0x45,2)])
        print("Native GX: first actual display copy",copies,flush=True)
        send([(0x52,(1<<14)|(1<<11)),(0x45,2)])
        status=Status();api.status(c.byref(status))
        if status.failed or status.displays!=2 or len(copies)!=2:
            raise RuntimeError(f"Actual native copy counts failed: {status.displays} {copies}")
        if copies[-1]["address"]!=0x100000 or any(abs(a-b)>3 for a,b in zip(copies[-1]["sample"],[82,90,82,240])):
            raise RuntimeError(f"GPU red clear readback mismatch: {copies}")
        if events.count((0x45,2))!=2:raise RuntimeError("PE finish effects missing")
        if timeline!=["copy","finish","copy","finish"]:
            raise RuntimeError(f"PE completion preceded its actual memory copy: {timeline}")
        # CPU EFB reads are ordered reads of current GPU work, including the
        # first frame. Aurora's opportunistic previous-frame snapshot may not
        # exist yet; its 'not ready' result is not a completed hardware read.
        cold_depth=c.c_uint32()
        if not api.peek(1,320,240,c.byref(cold_depth)):
            raise RuntimeError("Cold ordered CPU EFB depth read was unavailable")
        if cold_depth.value!=0xFFFFFF:
            raise RuntimeError(f"Cold cleared EFB depth mismatch: {cold_depth.value:08x}")
        cold_color=c.c_uint32()
        if not api.peek(0,320,240,c.byref(cold_color)) or cold_color.value!=0xFFFF0000:
            raise RuntimeError("Cold ordered EFB color read did not observe the red clear")
        # A clearing copy invalidates both CPU snapshots. No host presentation
        # or background snapshot request is needed to observe either change.
        for z in (0x123456,0xABCDEF,0xFFFFFF):
            send([(0x40,0x10),(0x51,z),(0x52,(1<<14)|(1<<11)),(0x45,2)])
            for x,y in ((0,0),(320,240),(639,479)):
                if not api.peek(1,x,y,c.byref(cold_depth)) or abs(cold_depth.value-z)>1:
                    raise RuntimeError(f"Ordered EFB depth retained stale clear: {cold_depth.value:08x} != {z:08x}")
        send([(0x40,0)])
        # Full retail command path: CP layout, XF matrices/projection/viewport,
        # BP TEV state, direct vertex bytes, native draw and EFB-to-MEM1 copy.
        def cp(reg,value):return b"\x08"+bytes([reg])+struct.pack(">I",value)
        def xf(reg,values):return b"\x10"+struct.pack(">I",((len(values)//4-1)<<16)|reg)+values
        def floats(values):return struct.pack(">"+"f"*len(values),*values)
        raw=cp(0x50,(1<<9)|(1<<13))+cp(0x60,0)+cp(0x70,1|(4<<1)|(5<<14))+cp(0x80,0)+cp(0x90,0)
        matrix=[1,0,0,0,0,1,0,0,0,0,1,0]
        raw+=xf(0,floats(matrix))
        raw+=xf(0x1018,struct.pack(">I",0))
        raw+=xf(0x101A,floats([320,-240,16777215,662,582,16777215]))
        raw+=xf(0x1020,floats([1,0,1,0,-1,0])+struct.pack(">I",1))
        raw+=xf(0x1009,struct.pack(">I",1))
        raw+=xf(0x100E,struct.pack(">I",1))+xf(0x1010,struct.pack(">I",1))
        raw+=b"".join(b"\x61"+struct.pack(">I",reg<<24|value) for reg,value in [
            (0x20,(342<<12)|342),(0x21,(981<<12)|821),(0x59,171|(171<<10)),
            (0x00,0x10),(0x28,0),(0x40,0),(0x41,0x18),(0x43,0),(0xF3,0x3F0000),
            (0xF6,4),(0xF7,14), # TEV swap table 0: R,G,B,A
            (0xC0,10|(15<<4)|(15<<8)|(15<<12)|(1<<19)),
            (0xC1,(5<<4)|(7<<7)|(7<<10)|(7<<13)|(1<<19))])
        raw+=b"\x80\0\4"
        for x,y in [(-1,-1),(1,-1),(1,1),(-1,1)]:raw+=floats([x,y,.5])+bytes([0,0,255,255])
        send_raw(raw)
        send([(0x52,(1<<14)|(1<<11)),(0x45,2)])
        api.status(c.byref(status))
        if not status.draws or status.failed or any(abs(a-b)>4 for a,b in zip(copies[-1]["sample"],[41,240,41,110])):
            raise RuntimeError(f"Retail native blue-quad draw failed: draws={status.draws}, copy={copies[-1]}")
        result={"result":"passed","library":str(library),"sha256":digest(library),
                "abi":abi,"threaded":args.threaded,"capabilities":api.capabilities,
                "copies":copies,"fifo_bytes":status.bytes,"readback_ns":status.readback_ns}
        result['ordered_cold_efb_peeks']=True
        result['depth_clear_invalidation_cases']=9
        result["draws"]=status.draws
        result["cache"]=str(cache)
        # Reuse the same surface under live GX state, then replace its bytes
        # at the same guest address. A cached draw must observe the new asset.
        surface_address=0x190000
        quad=raw[-67:]
        for color,expected in [(bytes([0,0,255,255]),[41,240,41,110])]*2+[
                (bytes([255,0,0,255]),[82,90,82,240]), (bytes([0,0,255,255]),[41,240,41,110])]:
            surface=bytearray(quad)
            for vertex in range(4):
                start=3+vertex*16+12
                surface[start:start+4]=color
            mem[surface_address:surface_address+len(surface)]=surface
            send_raw(b"\x40"+struct.pack(">II",surface_address,len(surface)))
            send([(0x52,(1<<14)|(1<<11)),(0x45,2)])
            if any(abs(a-b)>4 for a,b in zip(copies[-1]["sample"],expected)):
                raise RuntimeError(f"Reused display list had stale geometry: {copies[-1]}")
        result["display_list_reuse_and_replacement"]=True
        # Submit two adjacent surfaces in one FIFO burst. Both halves must
        # survive index rebasing, then an inline draw must overwrite them.
        def half_surface(left,right,color):
            return b"\x80\0\4"+b"".join(floats([x,y,.5])+bytes(color)
                for x,y in ((left,-1),(right,-1),(right,1),(left,1)))
        left=half_surface(-1,0,(0,255,0,255))
        right=half_surface(0,1,(255,0,0,255))
        mem[surface_address:surface_address+len(left)]=left
        mem[surface_address+128:surface_address+128+len(right)]=right
        send_raw(b"".join(b"\x40"+struct.pack(">II",addr,len(left))
                          for addr in (surface_address,surface_address+128)))
        for x,color in ((120,0xFF00FF00),(520,0xFFFF0000)):
            pixel=c.c_uint32()
            if not api.peek(0,x,240,c.byref(pixel)) or pixel.value!=color:
                raise RuntimeError(f"Joined display lists reordered vertices at {x}: {pixel.value:#x}")
        send_raw(quad)
        if not api.peek(0,520,240,c.byref(pixel)) or pixel.value!=0xFF0000FF:
            raise RuntimeError("Inline draw did not retire the preceding surfaces")
        result["mixed_surface_order"]=True
        # All five BP commands fit in one FIFO packet. Copy destinations must
        # use stream-position state, rather than the parser's final state.
        send([(0x4B,0x110000>>5),(0x52,1<<14),
              (0x4B,0x120000>>5),(0x52,1<<14),(0x45,2)])
        if [item["address"] for item in copies[-2:]]!=[0x110000,0x120000]:
            raise RuntimeError("Copy destination lost its FIFO stream position")
        result["ordered_copy_destinations"]=True
        # A native RGBA8 texture copy must preserve the hardware AR/GB planes
        # and BP row stride, including untouched bytes between tile rows.
        texture_address=0x240000
        c.memset(c.addressof(mem)+texture_address,0xA5,192)
        send([(0x49,0),(0x4A,((8-1)<<10)|(4-1)),
              (0x4B,texture_address>>5),(0x4D,3),(0x52,12<<3),(0x45,2)])
        expected=bytes([255,255])*16+bytes(32)
        if bytes(mem[texture_address:texture_address+64])!=expected or \
           bytes(mem[texture_address+96:texture_address+160])!=expected:
            raise RuntimeError("GPU RGBA8 copy did not encode actual red AR/GB planes")
        if bytes(mem[texture_address+64:texture_address+96])!=bytes([0xA5])*32:
            raise RuntimeError("Native texture copy overwrote BP stride padding")
        # GXSetTexCopyDst(Z16) encodes real format 0xB, not 0x3. A
        # half-scaled 8x8 depth copy occupies one 32-byte 4x4 tile. Decoding
        # this as Z24X8 doubles the write and corrupts the next guest object.
        depth_address=0x250000
        c.memset(c.addressof(mem)+depth_address,0xA5,128)
        send([(0x43,3),(0x49,0),(0x4A,(7<<10)|7),
              (0x4B,depth_address>>5),(0x4D,1),
              (0x52,(7<<3)|(1<<9)),(0x45,2)])
        if bytes(mem[depth_address:depth_address+32])==bytes([0xA5])*32:
            raise RuntimeError("GPU Z16 copy did not materialize in MEM1")
        if bytes(mem[depth_address+32:depth_address+128])!=bytes([0xA5])*96:
            raise RuntimeError("GPU Z16 copy exceeded its 32-byte guest tile")
        result["z16_halfscale_footprint"]=True
        send([(0x43,0)])
        # Hardware accepts an incomplete quad and produces no fragments.
        # A no-op must not poison the stream or suppress later valid draws.
        api.status(c.byref(status));draws_before=status.draws
        for primitive,count in [(0x80,3)]:
            vertices=bytes([primitive])+struct.pack(">H",count)
            vertices+=(floats([0,0,.5])+bytes([0,0,255,255]))*count
            send_raw(vertices)
            send([(0x45,2)])
            api.status(c.byref(status))
            if status.failed or status.draws!=draws_before:
                raise RuntimeError(f"Incomplete primitive {primitive:#x}/{count}: draws {draws_before}->{status.draws}, failed={status.failed}")
        api.status(c.byref(status))
        if status.failed or status.draws!=draws_before:
            raise RuntimeError("Incomplete retail primitives were rejected or rendered")
        result["incomplete_quad_no_fragments"]=True
        token_count=20000
        tokens_before=sum(reg==0x47 for reg,value in events)
        # Submit beyond the donor's bounded trace capacity in ONE host entry.
        # Small packets only exercise our handoff loop and can conceal missing
        # incremental trace draining inside the native parser.
        send([(0x47,n) for n in range(token_count)],chunk_size=((token_count*5+31)//32)*32)
        if [value for reg,value in events if reg==0x47][tokens_before:]!=list(range(token_count)):
            raise RuntimeError("Long-running FIFO lost hardware effects after its trace ring filled")
        # The IPL renders a frame in bands by changing BP's raster origin.
        # Render the same red-top/blue-bottom scene twice; the lower-origin
        # copy must contain its blue lower half, not a duplicate red top.
        send_raw(xf(0x101A,floats([32,-32,16777215,374,374,16777215])))
        def band_scene(origin_y,destination):
            send([(0x20,(342<<12)|342),(0x21,(405<<12)|405),
                  (0x59,171|((origin_y//2)<<10)),(0x49,0),(0x4A,(31<<10)|63),
                  (0x4B,destination>>5),(0x4D,4)])
            vertices=b""
            for y0,y1,color in [(0,1,bytes([255,0,0,255])),(-1,0,bytes([0,0,255,255]))]:
                vertices+=b"\x80\0\4"
                for x,y in [(-1,y0),(1,y0),(1,y1),(-1,y1)]:vertices+=floats([x,y,.5])+color
            send_raw(vertices)
            send([(0x52,(1<<14)|(1<<11))])
        band_scene(342,0x300000)
        band_scene(374,0x301000)
        send([(0x45,2)])
        if timeline[-3:]!=["copy","copy","finish"]:
            raise RuntimeError("Combined band fence did not materialize both copies before PE completion")
        for item,expected_yuv in zip(copies[-2:],[[82,90,82,240],[41,240,41,110]]):
            if any(abs(a-b)>4 for a,b in zip(item["sample"],expected_yuv)):
                raise RuntimeError(f"Raster-origin band duplication: {copies[-2:]}")
        clear_top,kept_bottom=c.c_uint32(),c.c_uint32()
        if not api.peek(0,32,16,c.byref(clear_top)) or not api.peek(0,32,48,c.byref(kept_bottom)) or \
           ((clear_top.value>>16)&255)<245 or (kept_bottom.value&255)<245:
            raise RuntimeError(f"Partial EFB clear damaged pixels outside its rectangle: {clear_top.value:08x} {kept_bottom.value:08x}")
        scanout=c.cast(c.addressof(mem)+0x300000,c.POINTER(c.c_uint8))
        if not api.present(scanout,64,64,128):raise RuntimeError("Actual VI scanout presentation failed")
        top,bottom=c.c_uint32(),c.c_uint32()
        if not api.peek(2,32,16,c.byref(top)) or not api.peek(2,32,48,c.byref(bottom)):
            raise RuntimeError("Actual GPU scanout readback failed")
        if ((top.value>>16)&255)<245 or (top.value&255)>8 or (bottom.value&255)<245 or ((bottom.value>>16)&255)>8:
            raise RuntimeError(f"Composed VI presentation differs from guest XFB: {top.value:08x} {bottom.value:08x}")
        api.status(c.byref(status))
        result.update(fifo_bytes=status.bytes,readback_ns=status.readback_ns,
                      texture_copies=status.textures,rgba8_cpu_copy=True,pe_completion_order=True,
                      long_fifo_events=token_count,raster_bands=True,presents=status.presents,vi_scanout=True,
                      partial_clear=True)
        # A GX_MTX2x4 texgen consumes exactly eight XF words. Its unwritten
        # third row must not discard the matrix. Sample the white right half
        # of an I8 tile using a constant translation; raw position UVs sample
        # its black left half at the center instead.
        tile_address=0x380000
        c.memmove(c.addressof(mem)+tile_address,bytes([0]*4+[255]*4)*4,32)
        send_raw(xf(0x101A,floats([320,-240,16777215,662,582,16777215]))+
                 xf(0x1018,struct.pack('>I',30<<6))+
                 xf(120,floats([0,0,0,.75,0,0,0,.5]))+
                 xf(0x103F,struct.pack('>I',1))+
                 xf(0x1040,struct.pack('>I',1<<2)))
        send([(0x00,0x11),(0x20,(342<<12)|342),(0x21,(981<<12)|821),
              (0x59,171|(171<<10)),(0x28,1<<6),(0x30,7),(0x31,3),
              (0x80,0),(0x84,0),(0x88,(1<<20)|(3<<10)|7),(0x94,tile_address>>5),
              (0xC0,8|(15<<4)|(15<<8)|(15<<12)|(1<<19)),
              (0xC1,(4<<4)|(7<<7)|(7<<10)|(7<<13)|(1<<19)),
              (0x49,0),(0x4A,(479<<10)|639),(0x4B,0x400000>>5),(0x4D,40)])
        raw=b'\x80\0\4'
        for x,y in [(-1,-1),(1,-1),(1,1),(-1,1)]:raw+=floats([x,y,.5])+bytes([255]*4)
        send_raw(raw)
        send([(0x52,1<<14),(0x45,2)])
        if any(abs(a-b)>4 for a,b in zip(copies[-1]['sample'],[235,128,235,128])):
            raise RuntimeError(f'Two-row texture matrix was discarded: {copies[-1]}')
        result['two_row_texture_matrix']=True
        # Reusing an unchanged texture must take the generation cache. A raw
        # CPU rewrite under the same address must affect the very next draw.
        api.status(c.byref(status));prior_hits=status.generation_hits
        send([(0x80,0),(0x84,0),(0x88,(1<<20)|(3<<10)|7),(0x94,tile_address>>5)])
        send_raw(raw);send([(0x52,1<<14),(0x45,2)])
        api.status(c.byref(status))
        if status.generation_hits<=prior_hits:raise RuntimeError('Texture generation cache was not used')
        c.memmove(c.addressof(mem)+tile_address,bytes(32),32);epoch_state['value']+=1
        send_raw(raw);send([(0x52,1<<14),(0x45,2)])
        if any(abs(a-b)>4 for a,b in zip(copies[-1]['sample'],[16,128,16,128])):
            raise RuntimeError('CPU rewrite retained stale cached texels')
        # Provider unavailable: hashing actual memory is a functioning fallback.
        epoch_state['available']=False
        c.memmove(c.addressof(mem)+tile_address,bytes([255]*32),32)
        send_raw(raw);send([(0x52,1<<14),(0x45,2)])
        if any(abs(a-b)>4 for a,b in zip(copies[-1]['sample'],[235,128,235,128])):
            raise RuntimeError('Portable hash fallback retained stale texels')
        api.status(c.byref(status))
        result.update(texture_generation_cache=True,cpu_texture_rewrite=True,
                      unavailable_epoch_fallback=True,generation_hits=status.generation_hits,
                      texture_hashes=status.hashes,epoch_queries=status.epoch_queries,
                      epoch_cached=status.epoch_cached)
        # EFB-copy shadows have the same coherence obligation. Sample a real
        # white GPU copy, then rewrite its tiled MEM1 bytes to black. Cover
        # both a tracked epoch change and a copy created without an epoch.
        def rgba_copy(address):
            send([(0x49,0),(0x4A,(3<<10)|3),(0x4B,address>>5),
                  (0x4D,2),(0x52,12<<3),(0x45,2)])
        def sample_rgba(address):
            send([(0x88,(6<<20)|(3<<10)|3),(0x94,address>>5),
                  (0x49,0),(0x4A,(479<<10)|639),(0x4B,0x400000>>5),(0x4D,40)])
            send_raw(raw);send([(0x52,1<<14),(0x45,2)])
        black_rgba=bytes([255,0])*16+bytes(32)
        epoch_state['available']=True
        rgba_copy(0x390000)
        api.status(c.byref(status));copy_hits_before=status.verified_copy_hits
        sample_rgba(0x390000)
        if any(abs(a-b)>4 for a,b in zip(copies[-1]['sample'],[235,128,235,128])):
            raise RuntimeError('Actual white EFB-copy shadow was not sampled')
        api.status(c.byref(status))
        if status.verified_copy_hits<=copy_hits_before:
            raise RuntimeError('Materialized EFB copy did not retain its verified GPU image')
        copy_misses_before=status.verified_copy_misses
        c.memmove(c.addressof(mem)+0x390000,black_rgba,64);epoch_state['value']+=1
        sample_rgba(0x390000)
        if any(abs(a-b)>4 for a,b in zip(copies[-1]['sample'],[16,128,16,128])):
            raise RuntimeError('Tracked CPU write retained an EFB-copy shadow')
        api.status(c.byref(status))
        if status.verified_copy_misses<=copy_misses_before:
            raise RuntimeError('CPU overwrite did not invalidate the verified GPU image')
        # The same bytes can be sampled through a different texture layout.
        # A red RGBA8 copy's first AR plane is white when interpreted as I8;
        # blindly returning its red GPU image would visibly violate that view.
        send([(0xC0,10|(15<<4)|(15<<8)|(15<<12)|(1<<19))])
        red=b'\x80\0\4'
        for x,y in [(-1,-1),(1,-1),(1,1),(-1,1)]:red+=floats([x,y,.5])+bytes([255,0,0,255])
        send_raw(red);rgba_copy(0x391000)
        red_pixel=c.c_uint32()
        if not api.peek(0,320,240,c.byref(red_pixel)) or red_pixel.value!=0xFFFF0000:
            raise RuntimeError('Texture-view regression did not establish its actual red source')
        api.status(c.byref(status));view_misses_before=status.verified_copy_misses
        send([(0xC0,8|(15<<4)|(15<<8)|(15<<12)|(1<<19)),
              (0x88,(1<<20)|(3<<10)|7),(0x94,0x391000>>5),
              (0x49,0),(0x4A,(479<<10)|639),(0x4B,0x400000>>5),(0x4D,40)])
        send_raw(raw);send([(0x52,1<<14),(0x45,2)])
        api.status(c.byref(status))
        if status.verified_copy_misses<=view_misses_before or any(
                abs(a-b)>4 for a,b in zip(copies[-1]['sample'],[235,128,235,128])):
            raise RuntimeError('Incompatible I8 view reused the red RGBA8 GPU image')
        result['efb_copy_reinterpreted_view']=True
        # Draw white again from the original I8 tile, then create an EFB
        # shadow while the provider is unavailable. Unknown is not unchanged.
        send([(0x88,(1<<20)|(3<<10)|7),(0x94,tile_address>>5)])
        send_raw(raw)
        epoch_state['available']=False
        rgba_copy(0x392000)
        c.memmove(c.addressof(mem)+0x392000,black_rgba,64)
        sample_rgba(0x392000)
        if any(abs(a-b)>4 for a,b in zip(copies[-1]['sample'],[16,128,16,128])):
            raise RuntimeError('Unknown epoch retained a stale EFB-copy shadow')
        api.status(c.byref(status))
        result.update(efb_shadow_cpu_rewrite=True,efb_shadow_unknown_epoch=True,
                      verified_copy_hits=status.verified_copy_hits,verified_copy_misses=status.verified_copy_misses,
                      draws=status.draws,fifo_bytes=status.bytes,readback_ns=status.readback_ns,
                      texture_copies=status.textures,generation_hits=status.generation_hits,
                      texture_hashes=status.hashes,epoch_queries=status.epoch_queries,
                      epoch_cached=status.epoch_cached)
        # Rebinding an identical texture within one service entry must not
        # split otherwise compatible quads. All actual vertices still draw.
        # A CPU write between entries must end that reuse immediately.
        epoch_state['available']=True
        c.memmove(c.addressof(mem)+tile_address,bytes([255]*32),32);epoch_state['value']+=1
        send([(0x80,0),(0x84,0),(0x88,(1<<20)|(3<<10)|7),(0x94,tile_address>>5),
              (0x49,0),(0x4A,(479<<10)|639),(0x4B,0x400000>>5),(0x4D,40)])
        api.status(c.byref(status));draws_before=status.draws
        repeated=b'\x61'+struct.pack('>I',0x94<<24|(tile_address>>5))
        pair=repeated+raw+repeated+raw
        send_raw(pair,chunk_size=(len(pair)+31)//32*32)
        send([(0x52,1<<14),(0x45,2)])
        api.status(c.byref(status))
        if status.draws-draws_before not in ((1,2) if args.threaded else (1,)) or any(abs(a-b)>4 for a,b in zip(copies[-1]['sample'],[235,128,235,128])):
            raise RuntimeError(f'Identical texture rebind split/lost quads: {status.draws-draws_before}, {copies[-1]}')
        c.memmove(c.addressof(mem)+tile_address,bytes(32),32);epoch_state['value']+=1
        send_raw(repeated+raw,chunk_size=(len(repeated+raw)+31)//32*32)
        send([(0x52,1<<14),(0x45,2)])
        if any(abs(a-b)>4 for a,b in zip(copies[-1]['sample'],[16,128,16,128])):
            raise RuntimeError('Entry-local texture reuse crossed a CPU write')
        result['entry_local_texture_rebind_fusion']=not args.threaded
        result['repeated_texture_draws_preserved']=True
        c.memmove(c.addressof(mem)+tile_address,bytes([255]*32),32);epoch_state['value']+=1
        placement=b''.join(b'\x61'+struct.pack('>I',reg<<24|value) for reg,value in
                          ((reg,0x9000+reg*32) for reg in (*range(0x8C,0x94),*range(0xAC,0xB4))))
        api.status(c.byref(status));draws_before=status.draws
        pair=repeated+raw+placement+repeated+raw
        send_raw(pair,chunk_size=(len(pair)+31)//32*32)
        send([(0x52,1<<14),(0x45,2)])
        api.status(c.byref(status))
        if status.draws-draws_before not in ((1,2) if args.threaded else (1,)) or any(abs(a-b)>4 for a,b in zip(copies[-1]['sample'],[235,128,235,128])):
            raise RuntimeError('Hardware texture-cache placement split/lost native quads')
        if any(reg not in (0x45,0x47,0x48) for reg,value in events):
            raise RuntimeError('Draw-only BP state escaped the renderer through the PE callback')
        result['cache_placement_preserves_draws_and_pe_contract']=True
        # Exercise integer GPU XFB encoding away from primary colors. Odd
        # heights and widths not divisible by the compute workgroup cover its
        # bounds; compare every useful byte to the portable conversion.
        rng=random.Random(0x584642)
        send([(0x49,0),(0x4A,(4<<10)|5),(0x4B,0x420000>>5),(0x4D,2),(0x4E,256),
              (0x41,0x18)])
        for _ in range(48):
            r,g,b=(rng.randrange(256) for _ in range(3))
            send([(0x4F,r|(255<<8)),(0x50,b|(g<<8)),
                  (0x52,(1<<14)|(1<<11)),(0x52,1<<14),(0x45,2)])
            yy=((66*r+129*g+25*b+128)>>8)+16
            uu=((-38*r-74*g+112*b+128)>>8)+128
            vv=((112*r-94*g-18*b+128)>>8)+128
            expected=bytes([yy,uu,yy,vv])*3
            for y in range(5):
                if bytes(mem[0x420000+y*64:0x420000+y*64+12])!=expected:
                    raise RuntimeError(f'GPU XFB integer encoding differs for RGB {(r,g,b)} row {y}')
        result['exact_xfb_color_cases']=48
        # Actual GPU VI decode must also match the old integer CPU decode,
        # including non-video-range values, clipping and odd byte strides.
        decoded=0
        for width,height,stride in ((2,1,5),(10,3,23)):
            source=bytes(rng.randrange(256) for _ in range(stride*height))
            storage=(c.c_uint8*len(source)).from_buffer_copy(source)
            if not api.present(storage,width,height,stride):raise RuntimeError('VI decode presentation failed')
            for y in range(height):
                for x in range(width):
                    offset=y*stride+(x//2)*4
                    yy=source[offset+(x%2)*2];d=source[offset+1]-128;e=source[offset+3]-128
                    expected=[max(0,min(255,value>>8)) for value in
                        (298*(yy-16)+409*e+128,298*(yy-16)-100*d-208*e+128,298*(yy-16)+516*d+128)]
                    value=c.c_uint32()
                    if not api.peek(2,x,y,c.byref(value)) or value.value!=(0xFF000000|expected[0]<<16|expected[1]<<8|expected[2]):
                        raise RuntimeError(f'GPU VI decode differs at {(width,height,x,y)}: {value.value:08x} {expected}')
                    decoded+=1
        result['exact_vi_decode_pixels']=decoded
        # A valid aligned list whose last command is truncated must fail parsing,
        # rather than merely exercising the resource alignment guard.
        c.memmove(c.addressof(mem)+0x200000,b"\0"*31+b"\x08",32)
        invalid=b"\x40"+struct.pack(">II",0x200000,32)
        invalid+=bytes(32-len(invalid))
        source=(c.c_uint8*32).from_buffer_copy(invalid)
        if api.fifo(source,32) and api.drain():raise RuntimeError("Unparsed display-list geometry was silently dropped")
        result["invalid_display_list_rejected"]=True
    except BaseException as error:
        print("Native GX check failed:",repr(error),flush=True)
        raise
    finally:
        print("Native GX: stopping",flush=True)
        api.stop()
        print("Native GX: unloading",flush=True)
        _ctypes.FreeLibrary(dll._handle)
        directory.close()
    write_json(data/"result.json",result)
    print(json.dumps({k:v for k,v in result.items() if k!="copies"}),flush=True)

if __name__=="__main__":main()
