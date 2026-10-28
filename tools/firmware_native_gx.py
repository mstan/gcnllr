# SPDX-License-Identifier: GPL-3.0-or-later
"""Adapt pinned BlueWake whole-function native replay to verified BIOS GX.

Only the compiler/runtime mechanism is reused. Entries, chunk layout and code
certificates belong to this BIOS, never the donor game's address table. Outputs
contain private guest-derived code and must remain outside the checkout.
"""
from pathlib import Path
import argparse
import hashlib
import json
import re
from common import ROOT,digest,write_json
from firmware_module import imported
from firmware_blocks import transform,LEAN_MARK

IPL='d32721f136943f8d8a5e6e38de6e9cc216492d4e21dee111176b8f13c9d85866'
DESCRAMBLED='bf6420c915705c41675f4922f082685a4aff4fad16ab75bc51b2ea8c631554e7'
ENTRIES=(0x8134C5EC,0x8134C178,0x8134D428,0x8134D4A0,0x8134DAC8,
         0x8134A844,0x8134D554,0x8134C350,0x8134C12C,0x8134D608,
         0x8134A97C,0x8134A8E0,0x8134E460,0x81349724)

# Complete cooperating operations, including helpers called before returning.
# These are content-qualified BIOS ranges, not title addresses. The original
# entry-only provider remains independently selectable. Explicit helper ends
# include every return path (memset has an early conditional return).
CALL_GROUPS={
    0x8134C350: ((0x813001C8,0x813002BC),),
    0x8134A97C: ((0x8134E714,0x8134E78C),),
    0x8134E460: ((0x8134E31C,0x8134E350),(0x8134E384,0x8134E3A8)),
}

def outlined_loops(text,start,support,out):
    """Expose compiler-outlined loop blocks to the native operation compiler.

    Reuse the exact generated instructions, prepaid copies and cycle costs.
    A loop call is a control transfer to those blocks, not a host C callback.
    The donor parser accepts one function per view, so retain separate private
    input views and merge their parsed blocks/copies into the owning chunk.
    """
    views=[]
    for match in re.finditer(r'^static void loop_([0-9A-F]{8})\(CPUState\* ctx\) \{\n',text,re.M):
        address=int(match[1],16)
        if not any(a<=address<b for a,b in support):continue
        end=text.index('\n}\n',match.end())
        body=text[match.end():end]
        stub=re.compile(r'    loop_'+match[1]+r'\(ctx\);\n    if \(ctx->pc == 0x([0-9A-F]{8})u\) goto label_\1;\n    return;\n')
        exits=set(stub.findall(text))
        if len(exits)!=1:raise ValueError('Unrecognized outlined-loop exit '+match[1])
        exit_address=int(next(iter(exits)),16)
        # Keep private fast-copy labels distinct from the parent and other
        # helper views. No instructions/register effects change here.
        base=1000000+(address&0x3fff)*256
        body=re.sub(r'\b(bwfast_|bwend_|bwslow_)(\d+)',lambda m:m[1]+str(base+int(m[2])),body)
        split=body.find('\nbwfast_')
        if split<0:raise ValueError('Outlined loop has no prepared native copy')
        body=body[:split]+f'\nreturn_dispatch_{start:08X}:\n    default: return;\n'+body[split:]
        folder=out/f'outlined-{address:08X}'
        (folder/'chunks_dol').mkdir(parents=True,exist_ok=True)
        put(folder/'chunks_dol'/f'chunk_loop_{start:08X}.c',f'\nvoid func_{start:08X}(CPUState* ctx_param) {{\n'+body+'\n}\n')
        views.append((folder,exit_address))
        text=stub.sub(f'    ctx->pc = 0x{address:08X}u;\n    return;\n',text)
    return text,views

def put(path,text):
    if not path.is_file() or path.read_text()!=text:path.write_text(text,newline='\n')

def once(text,old,new):
    if text.count(old)!=1:raise ValueError('Unknown pinned native replay form: '+old[:90])
    return text.replace(old,new)

def runtime(text):
    text=once(text,'#include "direct_calls.h"','')
    text=once(text,'#include "gather_pipe.h"','#include "compat.h"')
    text=once(text,'           bw_gather_pipe_write != NULL && bw_gather_pipe_bytes != NULL && s->ram != NULL &&',
                   '           gcn_firmware_services_ready() && s->ram != NULL &&')
    text=once(text,'           s->ram_size <= 0x02000000u', '           s->ram_size == 0x01800000u')
    text=once(text,'return bw_edge_filter_enabled && bw_edge_watch_ready && bw_host_quiet(s->cpu) && bw_edge_unwatched(address);',
                   '(void)s;(void)address;return false; /* Do not skip unknown owner boundaries. */')
    text=once(text,'return address - GC_RAM_BASE <= s->ram_size - size;',
                   'return size<=s->ram_size && address-GC_RAM_BASE<=s->ram_size-size;')
    helper=r'''/* Pending GPU generations remain real observations, including undo reads. */
GX_RUN u8* gx_observed(GxRun* s,u32 address,u32 size) {
    if(!gx_ram(s,address,size)){s->bad=true;return NULL;}
    const u32 offset=address-GC_RAM_BASE;
    if(gcn_native_memory_pending_range(offset,size) &&
       !gcn_native_memory_prepare_offset(offset,size,false)){s->bad=true;return NULL;}
    return s->ram+offset;
}
'''
    # The helper uses gx_ram, so insert after that definition.
    a=text.index('#define GX_LOAD')
    text=text[:a]+helper+'\n'+text[a:]
    text=once(text,'        return read(s->ram + (address - GC_RAM_BASE));',
        '        const u8* at=gx_observed(s,address,bits/8u);                      \\\n'
        '        return at ? read(at):0;')
    text=once(text,'    GxUndo* u = &s->log->undo[s->stores++];\n    u8* at = s->ram + (address - GC_RAM_BASE);',r'''
    if(s->bad || s->fp.bad)return;
    /* Conservative input boundary: do not replay a store into SDK code. */
    if(address<GCN_GX_CODE_END && (uint64_t)address+size>GCN_GX_CODE_FIRST){s->bad=true;return;}
    u8* at=gx_observed(s,address,size);
    if(!at)return;
    /* Prepare once for consecutive updates to one shadow register. Journals
     * are excluded at entry; all old bytes are retained for exact decline. */
    if(!s->stores || s->log->undo[s->stores-1].address!=address ||
       s->log->undo[s->stores-1].size!=size)
        if(!gcn_ipl_writing(s->cpu,address,size)){s->bad=true;return;}
    GxUndo* u = &s->log->undo[s->stores++];''')
    # The owner has already drained preceding CPU gather bytes at its edge.
    # Keep this call's bytes private until the entire native run succeeds.
    a=text.index('static __attribute__((noinline)) void gx_pipe_spill(')
    b=text.index('    cpu->downcount = s->downcount;',a)
    text=text[:a]+r'''GX_RUN void gx_commit(GxRun* s) {
    CPUState* cpu=s->cpu;
    if(s->pipe_length && !gcn_ipl_replay_fifo(cpu,s->log->pipe,s->pipe_length)) {
        /* This provider requires the bound byte sink; no partial bus retry. */
        cpu->exception|=PPC_EXC_PROGRAM;
    }
'''+text[b:]
    return text

def prepare(generated:Path,out:Path,*,closures:bool=False):
    from recompcore_build import firmware_identity
    generated=generated.resolve();out=out.resolve()
    if out==ROOT or out.is_relative_to(ROOT):raise ValueError('Keep private native GX outside the source checkout')
    parent=firmware_identity(generated)
    if parent.get('stage')!='complete' or parent['identity']['ipl']!=IPL or parent.get('caller_services'):
        raise ValueError('Native GX requires the verified original supported BIOS generation')
    image=generated.parents[1]/'descrambled.bin'
    if digest(image)!=DESCRAMBLED:raise ValueError('BIOS annotation source bytes differ')
    raw=image.read_bytes();out.mkdir(parents=True,exist_ok=True)
    inp=out/'input/chunks_dol';inp.mkdir(parents=True,exist_ok=True)
    gen=imported('native_gx_gen');memory=imported('lean_memory')
    inputs={str(image):digest(image),str(Path(__file__)):digest(Path(__file__)),
            str(generated/'generated.h'):digest(generated/'generated.h')}
    for name in ('firmware_module.py','firmware_blocks.py'):
        path=ROOT/'tools'/name;inputs[str(path)]=digest(path)
    for name in ('native_gx_gen','fast_blocks','lean_memory','chunk_pool'):
        path=ROOT/f'third_party/bluewake/scripts/windows/{name}.py';inputs[str(path)]=digest(path)
    support=sorted({r for ranges in CALL_GROUPS.values() for r in ranges}) if closures else []
    loop_views={}
    for start in sorted({a&~0x3fff for a in (*ENTRIES,*(r[0] for r in support))}):
        paths=list((generated/'chunks').glob(f'*_{start:08X}.c'))
        if len(paths)!=1:raise ValueError('Missing unique BIOS SDK chunk')
        path=paths[0];inputs[str(path)]=digest(path)
        text,_=transform(path.read_text(),lean=True)
        text=text.replace(LEAN_MARK,memory.LEAN_FAST_MARK);text,_=memory.transform(text)
        text=once(text,f'void func_{start:08X}(CPUState* ctx) {{',f'void func_{start:08X}(CPUState* ctx_param) {{')
        if closures:text,loop_views[start]=outlined_loops(text,start,support,out/'input')
        put(inp/path.name,text)
    class BiosGen(gen.Gen):
        def chunk(self,address):
            start=address&~0x3fff
            if start not in self.chunks:
                chunk=gen.Chunk(self.root,start)
                for folder,exit_address in loop_views.get(start,()):
                    view=gen.Chunk(folder,start)
                    if set(chunk.blocks)&set(view.blocks) or set(chunk.copies)&set(view.copies):
                        raise ValueError('Outlined native loop overlaps existing blocks/copies')
                    chunk.blocks.update(view.blocks);chunk.copies.update(view.copies)
                    chunk.next_leader.update({a:b if b is not None else exit_address for a,b in view.next_leader.items()})
                    for a in view.leaders:
                        if a not in chunk.next_leader:chunk.next_leader[a]=exit_address
                    chunk.bwend.update({a:b if b is not None else exit_address for a,b in view.bwend.items()})
                self.chunks[start]=chunk
            return self.chunks[start]
        def transform(self,native,chunk,leader,text,from_copy):
            if closures:
                loop_heads={int(folder.name.split('-')[1],16) for rows in loop_views.values() for folder,_ in rows}
                for transfer in re.finditer(r'    ctx->pc = 0x([0-9A-F]{8})u;\n    return;\n',text):
                    if int(transfer[1],16) in loop_heads:
                        # The parent's prepared copy can retain unreachable
                        # interior-entry code beyond the outlined transfer.
                        text=text[:transfer.end()];from_copy=True;break
            # The donor's terminal-instruction matcher requires a preceding
            # newline. A helper consisting solely of blr begins its prepaid
            # copy at byte zero; normalize that boundary so padding/data after
            # the unconditional return is never treated as executed code.
            return super().transform(native,chunk,leader,'\n'+text if closures else text,from_copy)
    compiler=BiosGen(out/'input',prefix='ipl_gx_');pieces=[];entries=[]
    for address in ENTRIES:
        offset=0x820+address-0x81300000
        end=next((address+i-offset+4 for i in range(offset,offset+4096,4)
                  if raw[i:i+4]==b'\x4e\x80\x00\x20'),None)
        if end is None:raise ValueError('Missing bounded BIOS SDK return')
        ranges=[(address,end),*(CALL_GROUPS.get(address,()) if closures else ())]
        native=gen.Native('BIOS GX '+hex(address),address,ranges)
        pieces.append(compiler.generate(native));h=0xcbf29ce484222325
        for value in raw[offset:offset+end-address]:h=((h^value)*0x100000001b3)&0xffffffffffffffff
        entries.append({'address':address,'end':end,'code_fnv':h,'blocks':native.blocks,
                        'ranges':ranges,'boundaries':sorted(native.boundaries)})
    donor=ROOT/'third_party/bluewake/cmake/composite'
    for name in ('native_gx_run.h','native_replay.h','inline_fp.h'):
        inputs[str(donor/name)]=digest(donor/name)
    header='#define GCN_GX_CODE_FIRST 0x%08Xu\n#define GCN_GX_CODE_END 0x%08Xu\n'%(min([*ENTRIES,*(r[0] for r in support)]),max(e['end']for e in entries))
    run=runtime((donor/'native_gx_run.h').read_text())
    if closures:
        # The HLE group owns its internal calls. No intermediate CPU/board
        # observer runs there: locals/staged stores/FIFO are published only
        # after the admitted operation succeeds. Every block still enforces
        # the earned CPU/device deadline; foreign code/IO still declines.
        run=once(run,'(void)s;(void)address;return false; /* Do not skip unknown owner boundaries. */',
            '(void)address;return !s->bad && !s->fp.bad; /* Owned native call-group edge. */')
    put(out/'native_gx_run.h',header+run)
    put(out/'gx_native.inc','\n'.join(pieces))
    code='''/* GPL-3.0-or-later: pinned native GX replay, adapted to BIOS caller contracts. */
#include "generated.h"
#include "compat.h"
#include "native_gx_run.h"
#include <stdio.h>
#include <stdlib.h>
static GxLog s_gx_log;
CPUState g_gx_fp_scratch;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-label"
#pragma clang diagnostic ignored "-Wunused-variable"
#pragma clang diagnostic ignored "-Wunused-but-set-variable"
#include "gx_native.inc"
#pragma clang diagnostic pop
typedef struct {u32 address,size;u64 hash;u8 bytes[1024];bool bound;u64 tries,runs,declines,skips;u32 window,bad,cooldown;} Entry;
static Entry entries[]={
'''+''.join(' {0x%08Xu,%du,0x%016Xull,{0},false,0,0,0,0,0,0,0},\n'%(e['address'],e['end']-e['address'],e['code_fnv'])for e in entries)+'''};
static bool captured[sizeof(entries)/sizeof(*entries)];
static bool capture_input(CPUState* cpu,unsigned index,const char* directory){
 if(captured[index])return true;
 captured[index]=true;
 if(!gcn_native_memory_prepare_offset(0,cpu->ram_size,false))return false;
 char name[2048];
 int n=snprintf(name,sizeof(name),"%s/%08X.cpu",directory,entries[index].address);
 if(n<0 || (size_t)n>=sizeof(name))return false;
 FILE* file=fopen(name,"wbx");if(!file)return false;
 bool ok=fwrite(cpu,1,sizeof(*cpu),file)==sizeof(*cpu);if(fclose(file))ok=false;
 n=snprintf(name,sizeof(name),"%s/%08X.mem1",directory,entries[index].address);
 if(n<0 || (size_t)n>=sizeof(name))return false;
 file=fopen(name,"wbx");if(!file)return false;
 if(fwrite(cpu->ram,1,cpu->ram_size,file)!=cpu->ram_size)ok=false;
 if(fclose(file))ok=false;
 fprintf(stderr,"[native-ipl-gx-capture] pc=%08X complete=%u\\n",entries[index].address,ok);
 return ok;
}
static void report(void){for(unsigned i=0;i<sizeof(entries)/sizeof(*entries);i++)fprintf(stderr,
 "[native-ipl-gx-locals] pc=%08X tries=%llu runs=%llu declines=%llu skipped=%llu\\n",entries[i].address,
 (unsigned long long)entries[i].tries,(unsigned long long)entries[i].runs,
 (unsigned long long)entries[i].declines,(unsigned long long)entries[i].skips);}
bool gcn_firmware_native_gx_entry(u32 address){switch(address){
'''+''.join(' case 0x%08Xu:\n'%e['address']for e in entries)+''' return true;default:return false;}}
bool gcn_firmware_native_gx_call(CPUState* cpu,u32 address){
 unsigned index;
 switch(address){
'''+''.join(' case 0x%08Xu:index=%d;break;\n'%(e['address'],i)for i,e in enumerate(entries))+''' default:return false;
 }
 if(!cpu || cpu->pc!=address || cpu->exception || !gcn_firmware_services_ready())return false;
 static bool reporting;if(!reporting){atexit(report);reporting=true;}
 Entry* e=entries+index;
 if(e->cooldown){--e->cooldown;++e->skips;return false;}
 ++e->tries;bool done=false;const u8* bytes=gcn_ipl_span(cpu,address,e->size);
 if(bytes && (e->bound ? !memcmp(bytes,e->bytes,e->size):gcn_aot_fnv1a64(bytes,e->size)==e->hash)){
  if(!e->bound){memcpy(e->bytes,bytes,e->size);e->bound=true;}
  static const char* capture_directory;static bool capture_checked;
  if(!capture_checked){capture_directory=getenv("GCNLLR_NATIVE_GX_CAPTURE");capture_checked=true;}
  if(capture_directory && *capture_directory){
   if(!capture_input(cpu,index,capture_directory))cpu->exception|=PPC_EXC_PROGRAM;
   return false; /* Diagnostic only: original AOT body executes every call. */
  }
  switch(index){
'''+''.join(('  case %d:\n#if GCNLLR_FIRMWARE_NATIVE_SAMPLER\n    done=gcn_ipl_texture_sampler(cpu);\n    if(done)break;\n#endif\n    done=ipl_gx_%08X(cpu,address)!=0;break;\n' if e['address']==0x8134C5EC else '  case %d:done=ipl_gx_%08X(cpu,address)!=0;break;\n')%(i,e['address'])for i,e in enumerate(entries))+'''  }
 }
 if(done)++e->runs;else{++e->declines;++e->bad;}
 if(++e->window==NATIVE_GATE_WINDOW){if(e->bad>=NATIVE_GATE_DECLINES)e->cooldown=NATIVE_GATE_SKIP;e->window=e->bad=0;}
 return done || gcn_firmware_services_failed();
}
'''
    if closures:
        certificates=[]
        for first,end in support:
            offset=0x820+first-0x81300000;h=0xcbf29ce484222325
            for value in raw[offset:offset+end-first]:h=((h^value)*0x100000001b3)&0xffffffffffffffff
            if not 0<end-first<=1024:raise ValueError('Unbounded native helper certificate')
            certificates.append((first,end-first,h))
        helpers='''typedef struct {u32 address,size;u64 hash;u8 bytes[1024];bool bound;} Helper;
static Helper helpers[]={
'''+''.join(' {0x%08Xu,%du,0x%016Xull,{0},false},\n'%v for v in certificates)+'''};
static bool helper_bound(CPUState* cpu,unsigned index) {
 Helper* h=helpers+index;const u8* bytes=gcn_ipl_span(cpu,h->address,h->size);
 if(!bytes)return false;
 if(h->bound)return !memcmp(bytes,h->bytes,h->size);
 if(gcn_aot_fnv1a64(bytes,h->size)!=h->hash)return false;
 memcpy(h->bytes,bytes,h->size);h->bound=true;return true;
}
static bool call_group_bound(CPUState* cpu,unsigned entry) {
 switch(entry) {
'''+''.join(' case %du:return '%ENTRIES.index(entry)+' && '.join('helper_bound(cpu,%du)'%support.index(r) for r in ranges)+';\n' for entry,ranges in CALL_GROUPS.items())+''' default:return true;
 }
}
'''
        code=once(code,'static bool captured[sizeof(entries)/sizeof(*entries)];',
            helpers+'\nstatic bool captured[sizeof(entries)/sizeof(*entries)];')
        code=once(code,' if(bytes && (e->bound ?', ' if(bytes && call_group_bound(cpu,index) && (e->bound ?')
    put(out/'native_gx.c',code)
    outputs={str(p):digest(p) for p in [out/'native_gx.c',out/'native_gx_run.h',out/'gx_native.inc',*(out/'input').rglob('*.c')]}
    record={'provider':'verified BIOS whole-function local-register GX replay','ipl':IPL,'inputs':inputs,
            'outputs':outputs,'entries':entries,'call_group_provider':'closures' if closures else 'entries',
            'helper_ranges':support,'qualification':'unqualified; native oracle and actual BIOS/audio/performance checks required'}
    write_json(out/'native-gx.json',record);return record

if __name__=='__main__':
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--firmware-native',type=Path,required=True);p.add_argument('--out',type=Path,required=True)
    a=p.parse_args();prepare(a.firmware_native,a.out)
