# SPDX-License-Identifier: MIT
"""Prepare the native firmware service group for its fixed CPU/MEM1 owner.

The service algorithms and external publication contract are unchanged.
Internal RAM addresses name the module's distinct fixed MEM1 object, so native
math/SDK work no longer aliases CPU registers through an opaque board pointer.
Generated private code remains outside the repository.
"""
from pathlib import Path
import re
from common import ROOT,digest,write_json
from firmware_services import prepare as prepare_sdk
from firmware_gx_staged import prepare as prepare_gx


def prepare(generated:Path,out:Path):
    if out.exists():raise ValueError('Use a fresh immutable local service preparation')
    sdk=out/'sdk';original=prepare_sdk(sdk)
    compat=sdk/'compat.h';text=compat.read_text(encoding='utf-8')
    text=text.replace('#include <string.h>','#include <string.h>\nextern u8 bw_guest_mem1[];',1)
    text,n=re.subn(r'\bc->ram\b','bw_guest_mem1',text)
    if n<8:raise ValueError('Unknown native SDK memory representation')
    compat.write_text(text,encoding='utf-8',newline='\n')
    gx=out/'gx';gx_record=prepare_gx(generated,gx)
    header=gx/'native_gx_run.h';text=header.read_text(encoding='utf-8')
    if text.count('    s->ram = cpu->ram;')!=1:raise ValueError('Unknown native GX memory owner')
    text=text.replace('    s->ram = cpu->ram;','    s->ram = bw_guest_mem1;',1)
    header.write_text(text,encoding='utf-8',newline='\n')
    sources=[sdk/(n+'.c') for n in ('ipl_math','ipl_gx','ipl_font')]+[gx/'native_gx.c',ROOT/'src/firmware_services/bridge.c']
    inputs={**original['sources'],**gx_record['inputs'],str(Path(__file__)):digest(Path(__file__)),
        str(ROOT/'tools/firmware_services.py'):digest(ROOT/'tools/firmware_services.py'),
        str(ROOT/'src/firmware_services/bridge.c'):digest(ROOT/'src/firmware_services/bridge.c')}
    outputs={str(p):digest(p) for folder in (sdk,gx) for p in folder.rglob('*') if p.is_file()}
    # Keep the original nested manifests as provenance, not cache authorities
    # for this distinct ownership preparation. The outer manifest hashes the
    # final adapted bytes and both original source identities.
    record={'provider':'local fixed CPU/MEM1 firmware SDK and register-local GX',
        'inputs':inputs,'outputs':outputs,'sources':[str(p) for p in sources],
        'sdk_include':str(sdk),'gx_include':str(gx),'sdk_parent':original,
        'gx_parent':gx_record,'qualification':'unbuilt native service ownership replacement'}
    write_json(out/'local-services.json',record);return record
