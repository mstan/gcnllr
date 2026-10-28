# SPDX-License-Identifier: MIT
"""Compose whole-call staged memory with the pinned register-local GX compiler.

The original in-place/undo provider remains independent. No runtime switching
or guest code/data is emitted into the repository by this adapter.
"""
from pathlib import Path
import json
from common import ROOT,digest,write_json
from firmware_native_gx import prepare as prepare_original,once


def prepare(generated:Path,out:Path,*,closures:bool=False):
    out=out.resolve();stamp=out/'native-gx.json'
    if stamp.is_file():
        record=json.loads(stamp.read_text())
        if record.get('staged_memory')!='whole-call-forwarded-writes-v1':
            raise ValueError('Native GX cache belongs to another memory provider')
        if record.get('call_group_provider','entries')!=('closures' if closures else 'entries'):
            raise ValueError('Native GX cache belongs to another call-group provider')
        for path,expected in {**record['inputs'],**record['outputs']}.items():
            if digest(Path(path))!=expected:raise ValueError('Staged GX input/output differs: '+path)
        return record
    record=prepare_original(generated,out,closures=closures)
    header=out/'native_gx_run.h';text=header.read_text()
    a=text.index('static __attribute__((noinline)) void gx_undo(')
    b=text.index('/* Decline: nothing changed. */',a)
    text=text[:a]+'''static void gx_undo(const GxLog* log,u8* ram,u32 stores) {
    (void)log;(void)ram;(void)stores; /* Staged values never changed RAM. */
}

'''+text[b:]
    a=text.index('#define GX_LOAD(');b=text.index('GX_RUN u8 gx_read8',a)
    text=text[:a]+'''#include "native_gx_staged.h"
#define GX_LOAD(bits,type,read) \\
    GX_RUN type gx_ld##bits(GxRun* s,u32 address) { \\
        return (type)gcn_gx_staged_load(s,address,bits/8u); \\
    }

'''+text[b:]
    a=text.index('GX_RUN void gx_ram_store(')
    b=text.index('/* clear_matching_reservation, on the run',a)
    text=text[:a]+'''GX_RUN void gx_ram_store(GxRun* s,u32 address,u64 value,u32 size) {
    gcn_gx_staged_store(s,address,value,size);
}

'''+text[b:]
    text=once(text,'GX_RUN void gx_commit(GxRun* s) {',
        'GX_RUN void gx_commit(GxRun* s) {\n'
        '    if(!gcn_gx_staged_commit(s)){s->cpu->exception|=PPC_EXC_PROGRAM;return;}')
    text='''/* gcnllr staged provider: upstream in-place/undo descriptions below
 * describe the retained floor. This variant stages values and publishes only
 * an accepted whole call; see native_gx_staged.h and its source certificate. */
'''+text
    header.write_text(text,newline='\n')
    source=ROOT/'src/firmware_services/native_gx_staged.h';target=out/source.name
    target.write_bytes(source.read_bytes())
    for path in (Path(__file__),source):record['inputs'][str(path.resolve())]=digest(path)
    for path in (header,target):record['outputs'][str(path)]=digest(path)
    record['staged_memory']='whole-call-forwarded-writes-v1'
    record['provider']='verified BIOS register-local GX with staged whole-call memory effects'
    write_json(stamp,record);return record
