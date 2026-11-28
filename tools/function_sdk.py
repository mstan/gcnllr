# SPDX-License-Identifier: MIT
"""Bind the standard SDK matrix ABI to the shared function-native HLE owner."""
from pathlib import Path
import re

PROFILE='function-matrix-v1'
LEAVES=(('PSMTXIdentity','GCN_SDK_MTX_IDENTITY',0x2c),
        ('PSMTXCopy','GCN_SDK_MTX_COPY',0x34),
        ('PSMTXConcat','GCN_SDK_MTX_CONCAT',0xcc),
        ('PSMTXMultVec','GCN_SDK_MTX_MULT_VEC',0x54),
        ('PSMTXMultVecSR','GCN_SDK_MTX_MULT_VEC_SR',0x54))

def bind(directory:Path,symbols:Path)->list[dict]:
    """Use certified title symbols after the consumer validates the original DOL.

    Both builds use the same generated source: the original bodies remain the
    explicit SDK-LLE compilation path. No runtime fallback/profile switch exists.
    """
    names={}
    for line in symbols.read_text(encoding='utf-8').splitlines():
        match=re.match(r'([A-Za-z_][A-Za-z_0-9]*) = \.text:(0x[0-9A-Fa-f]+);.*\btype:function\b.*\bsize:(0x[0-9A-Fa-f]+)',line)
        if match:names[match[1]]=(int(match[2],16),int(match[3],16))
    entries=[]
    for name,operation,size in LEAVES:
        if name not in names or names[name][1]!=size:
            raise ValueError('Unsupported SDK matrix binding: '+name)
        address=names[name][0]
        entries.append({'name':name,'operation':operation,'address':address,'size':size})
    pending={}
    found=set()
    for path in sorted(directory.glob('native_*.c')):
        source=path.read_text(encoding='utf-8')
        updated=source
        for entry in entries:
            signature=f'void dr_native_{entry["address"]:08X}(DrNativeCpu* cpu, u8* mem) {{'
            if signature not in source:continue
            if source.count(signature)!=1 or entry['name'] in found:
                raise ValueError('Duplicate SDK generated entry: '+entry['name'])
            begin=updated.index(signature)+len(signature)
            end=updated.index('\n}',begin)
            body=updated[begin:end]
            if 'gcn_native_function_sdk' in body:
                raise ValueError('SDK source was already bound; use a fresh generation')
            replacement=('\n#if GCNLLR_NATIVE_SDK\n    (void)mem;\n'
                f'    gcn_native_function_sdk(cpu,{entry["operation"]},0x{entry["address"]:08X}u);\n'
                '#else'+body+'\n#endif')
            updated=updated[:begin]+replacement+updated[end:]
            found.add(entry['name'])
        if updated!=source:
            pending[path]='#include "gcnllr/native_function_sdk.h"\n'+updated
    if found!={row['name'] for row in entries}:
        raise ValueError('Generated SDK matrix entries missing: '+str(sorted({row['name'] for row in entries}-found)))
    for path,text in pending.items():path.write_text(text,encoding='utf-8')
    return entries
