# SPDX-License-Identifier: MIT
"""Real-GPU copy-filter boundaries, pre-clear halos and immutable generations.

Windows DLL fixture. Hidden and muted; uses no guest assets. Run after building
the native provider. Uniform horizontal bands do not qualify chroma filtering.
"""
import argparse,ctypes as c,_ctypes,hashlib,json,os,pathlib,struct,sys
sys.dont_write_bytecode=True
P=pathlib.Path;ROOT=P(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools'))
from check_native_services import GX_ABI,Api,Config,Status,BP,WRITE,EPOCH,OWN,ACCESS,RETIRE,OwnedCopy,ScanoutSpan
from common import environment,digest
BASE=(0,0,21,22,21,0,0);TAPS=(4,8,10,12,10,12,8)
W,STRIDE=8,32
DISPLAY_COLOR=32
COPY_RANGE=64
class RangeApi(Api):
    _fields_=[('materialize_range',c.CFUNCTYPE(c.c_int,c.c_uint64,c.c_uint32,c.c_uint32))]
def save(path,value):path.write_text(json.dumps(value,indent=2)+'\n',encoding='utf-8')
def words(t):return sum(v<<(i*6) for i,v in enumerate(t[:4])),sum(v<<(i*6) for i,v in enumerate(t[4:]))
def fifo(items):
    raw=b''.join(b'\x61'+struct.pack('>I',r<<24|v) for r,v in items)
    return raw+bytes((-len(raw))%32)
def filtered_rows(rows,top,height,clamps,taps):
    weights=(sum(taps[:2]),sum(taps[2:5]),sum(taps[5:]))
    for y in range(top,top+height):
        before=max(top if clamps&1 else 0,y-1);after=min(top+height-1 if clamps&2 else 479,y+1)
        colors=[rows.get(before,(0,0,0)),rows.get(y,(0,0,0)),rows.get(after,(0,0,0))]
        yield tuple(min(255,sum(colors[i][channel]*weights[i] for i in range(3))//64) for channel in range(3))
def expected(rows,top,height,clamps,taps):
    output=b''
    for r,g,b in filtered_rows(rows,top,height,clamps,taps):
        yuv=[(66*r+129*g+25*b+128)//256+16,(-38*r-74*g+112*b+128)//256+128,
            (112*r-94*g-18*b+128)//256+128]
        output+=bytes([yuv[0],yuv[1],yuv[0],yuv[2]])*(W//2)
    return output
def run(library,out):
    out.mkdir(parents=True,exist_ok=False);os.environ.update(environment(out/'environment'))
    os.environ.update(SDL_AUDIO_DRIVER='dummy',SDL_VIDEO_WINDOW_ACTIVATE_WHEN_SHOWN='0',GCNLLR_GPU_VALIDATE='1')
    directory=os.add_dll_directory(str(library.parent));dll=c.CDLL(str(library))
    dll.gcnllr_native_gx_get_api.argtypes=[c.c_uint32];dll.gcnllr_native_gx_get_api.restype=c.POINTER(Api)
    api=dll.gcnllr_native_gx_get_api(GX_ABI).contents;mem=(c.c_uint8*(24*1024*1024))()
    events=[];owned={};errors=[];copies=[];rows={};stream=[];force_pending=[False];prepares=[]
    @BP
    def notify(user,reg,value):
        if reg==0x45:events.append('finish')
    @WRITE
    def write(user,address,pointer,size,flags,width,height,stride):
        if flags==2 and not (width or height or stride) and address+size<=len(mem):
            c.memmove(c.addressof(mem)+address,pointer,size)
            events.append('materialize-range')
            return 1
        if flags not in (1,3) or size<height*stride or width*2>stride or address+height*stride>len(mem):
            errors.append('Callback layout');return 0
        for y in range(height):c.memmove(c.addressof(mem)+address+y*stride,c.cast(pointer,c.c_void_p).value+y*stride,width*2)
        copies.append({'address':address,'flags':flags,'width':width,'height':height,'stride':stride})
        events.append('materialize' if flags&2 else 'copy');return 1
    @OWN
    def own(user,pointer):
        item=OwnedCopy.from_buffer_copy(pointer.contents);owned[item.token]=item;events.append('owned');return 1
    @ACCESS
    def pending(user,address,size):return int(force_pending[0])
    @ACCESS
    def prepare(user,address,size):prepares.append((address,size));return 1
    @RETIRE
    def retire(user,token):
        # This fixture's retained cases need deferred ownership. The eager
        # streamed group is covered by the real memory-owner/PE fixture.
        return 1
    for name in ('data','cache'):(out/name).mkdir(exist_ok=True)
    def config(resident):
        return Config(GX_ABI,b'GameCube filter boundary contract',str(out/'data').encode(),str(out/'cache').encode(),
            1,mem,len(mem),None,notify,write,EPOCH(),EPOCH(),own if resident else OWN(),pending if resident else ACCESS(),prepare if resident else ACCESS(),retire)
    def send(items,drain=True):
        raw=fifo(items);stream.append(raw)
        for offset in range(0,len(raw),32):
            data=(c.c_uint8*32).from_buffer_copy(raw[offset:offset+32]);assert api.fifo(data,32)
        if drain:assert api.drain()
    def status():
        value=Status();api.status(c.byref(value));return value
    def peeks(points):
        result=[]
        for y in points:
            value=c.c_uint32();assert api.peek(0,1,y,c.byref(value))
            rgb=rows.get(y,(0,0,0));target=0xff000000|rgb[0]<<16|rgb[1]<<8|rgb[2]
            assert value.value==target,(y,hex(value.value),hex(target));result.append([y,f'{value.value:08x}'])
        return result
    def set_filter(t):
        lo,hi=words(t);return [(0x53,lo),(0x54,hi)]
    def clear(top,height,rgb,left=0):
        red,green,blue=rgb
        send([(0x49,(top<<10)|left),(0x4a,((height-1)<<10)|(W-1)),(0x4b,0x40000>>5),
            (0x4f,0xff00|red),(0x50,green<<8|blue),(0x52,(1<<14)|(1<<11)|3),(0x45,2)])
        if left==0:
            for y in range(top,top+height):rows[y]=rgb
    def setup():
        send([(0xfe,0xffffff),(0x40,0x10),(0x41,0x18),(0x43,0),(0x4e,256),(0x4d,STRIDE>>5),(0x51,0xffffff)])
        clear(0,2,(255,0,0));clear(2,2,(0,255,0));clear(4,2,(0,0,255))
    def check_memory(name,address,height,target):
        active=b''.join(bytes(mem[address+y*STRIDE:address+y*STRIDE+W*2]) for y in range(height))
        padding=b''.join(bytes(mem[address+y*STRIDE+W*2:address+(y+1)*STRIDE]) for y in range(height))
        (out/(name+'-actual.bin')).write_bytes(active);(out/(name+'-expected.bin')).write_bytes(target)
        assert active==target,(name,active.hex(),target.hex())
        assert padding==bytes([0xa5])*len(padding)
        return {'name':name,'sha256':hashlib.sha256(active).hexdigest(),'pairs':[list(active[y*W*2:y*W*2+4]) for y in range(height)],'padding':True}
    report={'library':str(library),'sha256':digest(library),'eager_cases':[],'resident':None};active=False
    try:
        if not api.capabilities&4:
            cfg=config(False);assert api.start(c.byref(cfg));active=True;setup()
            # Untouched reset filter and an explicit all-zero filter both produce
            # black, despite independently verified colorful EFB source rows.
            cases=[('reset-zero',2,2,0,None),('written-zero',2,2,0,(0,)*7)]
            cases += [('crop-clamp-'+str(bits),2,2,bits,TAPS) for bits in range(4)]
            cases += [('physical-top',0,2,0,TAPS)]
            for index,(name,top,height,clamps,taps) in enumerate(cases):
                address=0x50000+index*0x1000;source=peeks(range(max(0,top-1),top+height+1))
                c.memset(c.addressof(mem)+address,0xa5,height*STRIDE);begin=len(events)
                send((set_filter(taps) if taps is not None else [])+[(0x49,top<<10),(0x4a,((height-1)<<10)|(W-1)),
                    (0x4b,address>>5),(0x52,(1<<14)|clamps),(0x45,2)])
                assert events[begin:]==['copy','finish'],events[begin:]
                item=check_memory(name,address,height,expected(rows,top,height,clamps,taps or (0,)*7))
                item.update(source_peeks=source,clamps=clamps,taps=list(taps or (0,)*7));report['eager_cases'].append(item)
            send(set_filter(BASE));clear(477,1,(255,0,0));clear(478,1,(0,255,0));clear(479,1,(0,0,255))
            source=peeks((477,478,479));address=0x58000;c.memset(c.addressof(mem)+address,0xa5,2*STRIDE)
            send(set_filter(TAPS)+[(0x49,478<<10),(0x4a,(1<<10)|(W-1)),(0x4b,address>>5),(0x52,1<<14),(0x45,2)])
            item=check_memory('physical-bottom',address,2,expected(rows,478,2,0,TAPS));item['source_peeks']=source;report['eager_cases'].append(item)
            # Two eager copies share a publication boundary. The second must
            # see the first copy's clear, while the first sees its original halo.
            left=12
            crop_rows={1:(255,0,0),2:(0,255,0),3:(0,255,0),4:(0,0,255)}
            for y,color in crop_rows.items():
                clear(y,1,color,left)
            address_a,address_b=0x59000,0x5a000
            for destination in (address_a,address_b):
                c.memset(c.addressof(mem)+destination,0xa5,2*STRIDE)
            begin=len(events)
            send(set_filter(TAPS)+[(0x49,(2<<10)|left),(0x4a,(1<<10)|(W-1)),(0x4b,address_a>>5),
                (0x4f,0xffff),(0x50,0xffff),(0x52,(1<<14)|(1<<11))]+
                set_filter(BASE)+[(0x4b,address_b>>5),(0x52,1<<14),(0x45,2)])
            assert events[begin:]==['copy','copy','finish'],events[begin:]
            report['eager_cases'].append(check_memory('offset-before-clear',address_a,2,
                expected(crop_rows,2,2,0,TAPS)))
            report['eager_cases'].append(check_memory('offset-after-clear',address_b,2,
                expected({2:(255,255,255),3:(255,255,255)},2,2,0,BASE)))
            assert not status().failed and not errors
            api.stop();active=False;events.clear();rows.clear()
        else:
            assert api.capabilities&16, "Retained fixture requires composed async mode"
            report["eager_cases_skipped"]="Build-selected observed-copy group; eager cases belong to eager-provider run"
        cfg=config(True);assert api.start(c.byref(cfg));active=True
        send(set_filter(BASE));setup()
        for token in list(owned):assert api.materialize(token);api.release(token);del owned[token]
        initial_materializations=status().resident_materializations
        source=peeks(range(6));target_a=expected(rows,2,2,0,TAPS);target_b=bytes([16,128,16,128])*(W//2)*2
        color_a=list(filtered_rows(rows,2,2,0,TAPS))
        address_a,address_b=0x61000,0x62000
        for address in (address_a,address_b):c.memset(c.addressof(mem)+address,0xa5,2*STRIDE)
        begin=len(events)
        # Two pending copies encode together with distinct immutable parameter
        # buffers. A captures colorful neighbors before white clear; B uses
        # zero taps before blue clear. Neither may sample the later blue EFB.
        send(set_filter(TAPS)+[(0x49,2<<10),(0x4a,(1<<10)|(W-1)),(0x4b,address_a>>5),
            (0x4f,0xffff),(0x50,0xffff),(0x52,(1<<14)|(1<<11))]+
            set_filter((0,)*7)+[(0x4b,address_b>>5),(0x4f,0xff00),(0x50,0xff),
            (0x52,(1<<14)|(1<<11)),(0x45,2)])
        assert events[begin:]==['owned','owned','finish'],events[begin:]
        assert len(owned)==2 and status().resident_materializations==initial_materializations
        for y in (2,3):rows[y]=(0,0,255)
        clear_peeks=peeks(range(6))
        for address in (address_a,address_b):assert bytes(mem[address:address+2*STRIDE])==bytes([0xa5])*(2*STRIDE)
        tokens=list(owned)
        assert api.present_copy(tokens[0],W,2,STRIDE)
        assert status().resident_materializations==initial_materializations
        assert bytes(mem[address_a:address_a+2*STRIDE])==bytes([0xa5])*(2*STRIDE)
        if api.capabilities&DISPLAY_COLOR:
            observed=[]
            for token,expected_rows in ((tokens[0],color_a),(tokens[1],[(0,0,0)]*2),(tokens[0],color_a)):
                assert api.present_copy(token,W,2,STRIDE)
                for y,(red,green,blue) in enumerate(expected_rows):
                    value=c.c_uint32();assert api.peek(2,2,y,c.byref(value))
                    expected_color=0xff000000|red<<16|green<<8|blue
                    assert value.value==expected_color,(y,value.value,expected_color)
                    observed.append(value.value)
            assert status().resident_materializations==initial_materializations
            report['direct_scanout_colors']=observed
        if api.capabilities&8:
            # Compare the real GPU composition against the same packed bytes
            # uploaded through the ordinary VI path. Sources are immutable
            # generations in reversed order, with no guest-RAM publication.
            packed=target_b+target_a
            data=(c.c_uint8*len(packed)).from_buffer_copy(packed)
            assert api.present(data,W,4,W*2)
            def scanout():
                out=[]
                for y in range(4):
                    value=c.c_uint32();assert api.peek(2,2,y,c.byref(value));out.append(value.value)
                return out
            reference=scanout()
            plan=(ScanoutSpan*2)(ScanoutSpan(tokens[1],0,0,len(target_b)),
                                 ScanoutSpan(tokens[0],0,len(target_b),len(target_a)))
            assert api.present_spans(plan,2,W,4)==1
            assert scanout()==reference
            cpu_address=0x63000;cpu_row=target_b[:W*2]
            c.memmove(c.addressof(mem)+cpu_address,cpu_row,len(cpu_row))
            mixed_bytes=cpu_row+target_a+target_b[W*2:]
            data=(c.c_uint8*len(mixed_bytes)).from_buffer_copy(mixed_bytes)
            assert api.present(data,W,4,W*2);mixed_reference=scanout()
            mixed=(ScanoutSpan*3)(ScanoutSpan(0,cpu_address,0,W*2),
                ScanoutSpan(tokens[0],0,W*2,len(target_a)),
                ScanoutSpan(tokens[1],W*2,W*6,W*2))
            force_pending[0]=True
            assert api.present_spans(mixed,3,W,4)==1 and scanout()==mixed_reference
            force_pending[0]=False
            assert (cpu_address,W*2) in prepares
            # Return before the queued worker consumes transient caller bytes,
            # and reuse the same scanout buffer across several pending frames.
            # The last GPU scanout must still match the immutable final input.
            for index in range(6):
                transient=(c.c_uint8*len(mixed_bytes)).from_buffer_copy(mixed_bytes if index&1 else packed)
                assert api.present(transient,W,4,W*2)
                c.memset(transient,0,len(transient))
            assert scanout()==mixed_reference
            # Replace geometry while old work may remain queued, then reuse it.
            short=(c.c_uint8*len(target_a)).from_buffer_copy(target_a)
            assert api.present(short,W,2,W*2)
            transient=(c.c_uint8*len(mixed_bytes)).from_buffer_copy(mixed_bytes)
            assert api.present(transient,W,4,W*2) and scanout()==mixed_reference
            plan[1].destination_offset+=4
            assert api.present_spans(plan,2,W,4)==0
            plan[1].destination_offset-=4;plan[0].source_offset=1
            assert api.present_spans(plan,2,W,4)==0
            assert status().resident_materializations==initial_materializations
            report['composed_scanout']={'reversed_generations':True,'gpu_pixels_match_uploaded_reference':True,
                'mixed_cpu_gpu_rows':True,'queued_transient_inputs':True,'queued_geometry_changes':True,
                'no_materialization':True,'malformed_layouts_declined':True,'rgba_samples':reference}
        assert api.materialize(tokens[1]);item_b=check_memory('resident-zero-generation',address_b,2,target_b)
        assert api.materialize(tokens[0]);item_a=check_memory('resident-filter-generation',address_a,2,target_a)
        report['resident']={'generation_a':item_a,'generation_b':item_b,'source_before':source,'source_after_clears':clear_peeks,
            'publication_order':['owned','owned','finish'],'cpu_bytes_deferred':True,'present_without_mem1_materialization':True,
            'materialization_order':['B','A'],'distinct_filter_params':True,'preclear_halo_retained':True}
        if api.capabilities&COPY_RANGE:
            ranged=c.cast(c.pointer(api),c.POINTER(RangeApi)).contents
            dense=[0x65000,0x66000]
            for destination in dense:c.memset(c.addressof(mem)+destination,0xa5,64)
            begin=len(owned)
            send(set_filter(TAPS)+[(0x49,2<<10),(0x4a,(1<<10)|15),(0x4b,dense[0]>>5),
                (0x52,1<<14),(0x4b,dense[1]>>5),(0x52,1<<14),(0x45,2)])
            full,partial=list(owned)[begin:]
            assert api.materialize(full)
            assert ranged.materialize_range(partial,20,32)==1
            reference=bytes(mem[dense[0]:dense[0]+64])
            assert len(set(reference[20:52]))>3
            actual=bytes(mem[dense[1]:dense[1]+64])
            assert actual==b'\xa5'*20+reference[20:52]+b'\xa5'*12
            report['partial_gpu_encode']={'offset':20,'size':32,'untouched_bytes':32}
        assert not status().failed and not errors
        report['status']='passed';return report
    finally:
        if active:
            for token in list(owned):api.release(token)
            api.stop()
        _ctypes.FreeLibrary(dll._handle);directory.close()
        (out/'fifo.bin').write_bytes(b''.join(stream));report['fifo_sha256']=hashlib.sha256(b''.join(stream)).hexdigest()
        save(out/'result.json',report)
if __name__=='__main__':
    p=argparse.ArgumentParser();p.add_argument('--library',type=P,required=True);p.add_argument('--out',type=P,required=True)
    a=p.parse_args();print(json.dumps(run(a.library.resolve(),a.out.resolve()),indent=2))
