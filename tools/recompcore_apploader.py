# SPDX-License-Identifier: MIT
"""Compile a disc's real first-stage apploader for the native CPU ABI."""
from __future__ import annotations
import argparse
import hashlib
import json
import re
from pathlib import Path
import struct
from common import digest,environment,run,work_root,write_json
from native_system import resolve_system_calls
from recompcore_firmware import dol_image


def relocated_cache_callback(base: int, code: bytes, entry: int) -> tuple[int, bytes] | None:
    """Recover the SDK apploader's relocated return routine from its installer.

    The entry stub calls the installer, then returns through an address loaded
    into LR. Only accept the matching copy to that address. The IPL still runs
    the copy and the normal per-instruction guards check live RAM on dispatch.
    """
    def address(high, low):
        return ((high & 0xffff) << 16) + ((low & 0xffff) ^ 0x8000) - 0x8000

    offset = entry - base
    if offset < 0 or offset & 3 or offset + 32 > len(code):
        return None
    call, high, low, mtlr, ret = struct.unpack_from('>5I', code, offset + 12)
    # bl install; lis r5,ha(dest); addi r5,r5,lo(dest); mtlr r5; blr
    if (call & 0xfc000003, high >> 16, low >> 16, mtlr, ret) != (
            0x48000001, 0x3ca0, 0x38a5, 0x7ca803a6, 0x4e800020):
        return None
    dest = address(high, low)
    if dest & 3 or not base + len(code) <= dest < 0x81800000:
        return None
    branch = ((call & 0x03fffffc) ^ 0x02000000) - 0x02000000
    install = offset + 12 + branch
    if not 0 <= install < len(code):
        return None
    # In the installer r30 holds the destination, r29 the source, and
    # r31 = end - source. The SDK bounds the copy to its 128-byte slot.
    setup = struct.Struct('>11I')
    for pos in range(install, min(install + 256, len(code) - setup.size + 1), 4):
        words = setup.unpack_from(code, pos)
        if words[0] == 0x4e800020:
            break
        if tuple(word >> 16 for word in words[:8]) != (
                0x3fc0, 0x3bde, 0x3c60, 0x3ba3, 0x3c60, 0x3883, 0x3c60, 0x3803):
            continue
        if words[8:] != (0x7fe40050, 0x38000000, 0x281f0080):
            continue
        start = address(*words[2:4])
        end = address(*words[6:8])
        if (address(*words[:2]) != dest or address(*words[4:6]) != start or
                (start | end) & 3 or not base <= start < end <= base + len(code) or
                end - start > 128 or dest + (end - start) > 0x81800000):
            continue
        body = code[start - base:end - base]
        if (body.endswith(struct.pack('>I', ret)) and
                any(op & 0xfc0007ff == 0x7c0007ac for op, in struct.iter_unpack('>I', body))):
            return dest, body
    return None


def prepare(work:Path,compiler:Path,image:Path,jobs:int=2,captures:list[Path]|None=None,lengths:dict[int,int]|None=None,
            physical_dol:Path|None=None,physical_pages:list[int]|None=None,region_captures:list[Path]|None=None)->Path:
    data=image.read_bytes()
    if len(data)<32:raise ValueError('Truncated apploader image')
    entry,size,trailer=struct.unpack_from('>3I',data,16)
    if not 0<size<=0x200000 or size&3 or len(data)!=32+size+trailer or not 0x81200000<=entry<0x81200000+size:
        raise ValueError('Unsupported apploader layout')
    identity={'image':digest(image),'compiler':digest(compiler),'generator':digest(Path(__file__)),
              'system_codegen':digest(Path(__file__).with_name('native_system.py')),'cpu_abi':6}
    sections=[(0x81200000,data[32:32+size])]
    if physical_pages:
        if not physical_dol:raise ValueError('Physical native pages need their original DOL')
        dol=physical_dol.read_bytes()
        if len(dol)<256:raise ValueError('Truncated DOL header')
        identity['physical_dol']={'sha256':digest(physical_dol),'pages':physical_pages}
        for page in physical_pages:
            if page&4095 or not 0<=page<0x01800000:raise ValueError('Invalid physical MEM1 page')
            cached=page|0x80000000;payload=None
            for index in range(7):
                offset=struct.unpack_from('>I',dol,index*4)[0]
                address=struct.unpack_from('>I',dol,0x48+index*4)[0]
                size_bytes=struct.unpack_from('>I',dol,0x90+index*4)[0]
                if address<=cached and cached+4096<=address+size_bytes:
                    at=offset+cached-address
                    if at+4096>len(dol):raise ValueError('DOL text extends past input')
                    payload=dol[at:at+4096];break
            if payload is None:raise ValueError('Physical page is not entirely within original DOL text')
            sections.append((page,payload))
    identity['miss_captures']=[]
    for capture in (captures or [])+(region_captures or []):
        proof=json.loads(capture.read_text(encoding='utf-8'))
        summary=proof.get('summary') or {}
        if summary.get('cpu_interpreter_instructions')!=0 or not summary.get('native_misses'):
            raise ValueError('Extra code requires an actual native-miss capture with no CPU interpreter execution')
        log=capture.parent/'host.log';text=log.read_text(encoding='utf-8',errors='replace')
        kind='region' if capture in (region_captures or []) else 'bytes'
        matches=list(re.finditer(r'^\[system-native-miss-'+kind+r'\] address=([0-9A-F]{8}) size=(\d+) data=([0-9A-F]+)$',text,re.MULTILINE))
        if not matches:raise ValueError('Native miss has no captured instruction bytes')
        match=matches[-1];start=int(match[1],16);payload=bytes.fromhex(match[3])
        # Old diagnostic logs name the cached RAM window even for a physical
        # exception PC. Compile at the actual PC, preserving its LR/SRR rules.
        if summary['pc']<0x01800000 and (start&0x1FFFFFFF)==(summary['pc']&~127):start&=0x1FFFFFFF
        valid=(0x80000000<=start<start+len(payload)<=0x81800000 or 0<=start<start+len(payload)<=0x01800000)
        if len(payload)!=int(match[2]) or start&3 or len(payload)&3 or not valid:
            raise ValueError('Unsupported captured code range')
        if not start<=summary['pc']<start+len(payload):raise ValueError('Capture does not cover the failed PC')
        length=(lengths or {}).get(start,len(payload))
        if not 0<length<=len(payload) or length&3 or not start<=summary['pc']<start+length:
            raise ValueError('Invalid captured instruction extent')
        payload=payload[:length]
        if any(start<a+len(b) and a<start+len(payload) for a,b in sections):raise ValueError('Captured code overlaps another image')
        sections.append((start,payload))
        identity['miss_captures'].append({'receipt':digest(capture),'log':digest(log),'start':start,
            'bytes':hashlib.sha256(payload).hexdigest()})
    callback = relocated_cache_callback(*sections[0], entry)
    if callback and len(sections) < 7:
        start, payload = callback
        # Explicit legacy captures already covering the slot take precedence.
        if not any(start < a + len(b) and a < start + len(payload) for a,b in sections):
            sections.append(callback)
            identity['relocated_callback'] = {'start': start, 'size': len(payload),
                                               'sha256': hashlib.sha256(payload).hexdigest()}
    key=hashlib.sha256(json.dumps(identity,sort_keys=True).encode()).hexdigest()[:12]
    base=work/'recompcore-system'/('apploader-'+key);stamp=base/'apploader-native.json'
    if stamp.is_file():
        prior=json.loads(stamp.read_text())
        if prior['identity']==identity and all(digest(base/n)==h for n,h in prior['outputs'].items()):return base/'native/generated'
        raise ValueError('Existing generation differs from its receipt')
    base.mkdir(parents=True,exist_ok=True)
    source=base/'compiler-input.dol';source.write_bytes(dol_image(sections,entry))
    run([compiler,'--gamecube','--cpu','gekko','--semantics','exact','--instrumentation','none',
         '--partition-instructions','1024','-j'+str(jobs),source,base/'native'],
        env=environment(work),log=base/'generate.log')
    generated=base/'native/generated'
    files=sorted(generated.glob('*.[ch]'))+sorted((generated/'chunks').glob('*.c'))
    guard_count=0
    for p in files:
        rewritten=re.sub(r'\b(func_[0-9A-Fa-f]{8})\b',r'\g<1>_apploader_'+key,p.read_text(encoding='utf-8'))
        if p.suffix=='.c':
            rewritten,_=resolve_system_calls(rewritten)
            def guard(match):
                nonlocal guard_count
                pc=int(match[2],16)
                original=next((b[pc-a:pc-a+4] for a,b in sections if a<=pc<a+len(b)),None)
                if original is None or len(original)!=4:raise ValueError('Instruction guard outside compiler input')
                guard_count+=1
                return (match[1]+'if (read_be32(ctx->ram + 0x%Xu) != 0x%08Xu) { ctx->pc=0x%08Xu; gcn_apploader_instruction_miss=1; return; }\n'%(pc&0x1FFFFFFF,int.from_bytes(original,'big'),pc)+match[0])
            rewritten=re.sub(r'^(\s*)// ([0-9A-Fa-f]{8}):[^\n]*',guard,rewritten,flags=re.MULTILINE)
        if p.name=='generated.h':rewritten+='\nextern unsigned gcn_apploader_instruction_miss;\n'
        p.write_text(rewritten,encoding='utf-8',newline='\n')
    if not guard_count:raise ValueError('No static instruction guards emitted')
    header=generated/'apploader_identity.h'
    arrays=[];initializers=[]
    for index,(start,payload) in enumerate(sections):
        name='gcn_apploader_source_'+str(index)
        arrays.append('static const unsigned char '+name+'[]={\n'+
            '\n'.join(','.join('0x%02X'%b for b in payload[i:i+24])+',' for i in range(0,len(payload),24))+'\n};\n')
        initializers.append('{.start=0x%08Xu,.size=%uu,.source=%s,.dispatch=dispatch,.instruction_guarded=true}'%(start,len(payload),name))
    header.write_text(''.join(arrays)+'\n#define GCN_APPLOADER_IMAGE_INITIALIZERS '+','.join(initializers)+'\n',encoding='utf-8')
    files.append(header)
    write_json(stamp,{'identity':identity,'entry':entry,'size':size,'trailer_size':trailer,'instruction_guards':guard_count,
        'outputs':{p.relative_to(base).as_posix():digest(p) for p in files},
        'initialization':'none; real IPL/DI must install source before native entry','qualification':'unverified'})
    return generated


def main():
    p=argparse.ArgumentParser(description=__doc__);p.add_argument('--work-root',required=True)
    p.add_argument('--compiler',required=True,type=Path);p.add_argument('--image',required=True,type=Path)
    p.add_argument('--miss-capture',action='append',type=Path,default=[])
    p.add_argument('--region-capture',action='append',type=Path,default=[])
    p.add_argument('--capture-length',action='append',default=[],metavar='START=BYTES')
    p.add_argument('--physical-dol',type=Path)
    p.add_argument('--physical-page',action='append',type=lambda s:int(s,0),default=[])
    p.add_argument('--jobs',type=int,default=2);args=p.parse_args()
    if args.jobs<1:p.error('jobs must be positive')
    lengths={int(a,0):int(b,0) for a,b in (item.split('=',1) for item in args.capture_length)}
    print(prepare(work_root(args.work_root),args.compiler.resolve(),args.image.resolve(),args.jobs,args.miss_capture,lengths,
                  args.physical_dol,args.physical_page,args.region_capture))


if __name__=='__main__':main()
