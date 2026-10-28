# SPDX-License-Identifier: MIT
"""Run the maintained BIOS SDK contracts against the current CPU ABI."""
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import unittest

ROOT=Path(__file__).resolve().parents[1]
sys.path.insert(0,str(ROOT/'tools'))
from firmware_services import prepare,hook,prepare_firmware,ENTRIES
from common import digest,write_json


SUPPORT=r'''#include "compat.h"
#include <stdlib.h>
bool g_ppc_guest_aliases_overlap_mem1;
u32 g_ppc_guest_alias_generation;
PPCMemWriteJournal g_mem_write_journal;
void* g_mem_write_journal_user;
bool ppc_guest_alias_resolve(u32 a,u32 n,u8** p,u32* offset) {
    (void)a;(void)n;(void)p;(void)offset;return false;
}
static bool writing(void* unused,CPUState* c,u32 a,u32 n) {
    (void)unused;(void)c;(void)a;(void)n;return true;
}
bool cpu_init(CPUState* c) {
    memset(c,0,sizeof(*c));c->ram_size=GC_MAIN_RAM_SIZE;
    c->ram=calloc(1,c->ram_size);
    GcnFirmwareServices config={0};config.writing=writing;
    gcn_firmware_services_bind(&config);return c->ram!=NULL;
}
void cpu_free(CPUState* c) {free(c->ram);}
'''


def oracle_free(text):
    """Retain the existing ROM-free contracts; interpreter oracle is separate.

    Its optional private-ROM branch belongs to the old CPU ABI. This suite
    executes actual adapted native providers and reuses the independent caller
    expectations, never a stub claiming to be an instruction oracle.
    """
    text=re.sub(r'^#include "[^"\n]+"\n','',text,flags=re.M)
    start=text.index('if (argc==2) {')
    first=text.index('{',start);depth=1;at=first+1
    while depth:
        depth+=(text[at]=='{')-(text[at]=='}');at+=1
    text=text[:start]+text[at:]
    text=re.sub(r'\b\w+[.]cycles\b','gcn_ipl_spent',text)
    return '#include "compat.h"\n'+text


class FirmwareServices(unittest.TestCase):
    def test_derived_manifest_reuses_unchanged_sources_and_rejects_edits(self):
        from recompcore_build import firmware_identity
        with tempfile.TemporaryDirectory(prefix='gcnllr-bios-manifest-') as temporary:
            work=Path(temporary);base=work/'parent';generated=base/'native/generated'
            (generated/'chunks').mkdir(parents=True)
            (generated/'generated.h').write_text('/* caller contract fixture */\n')
            changed=generated/'chunks/changed.c';unchanged=generated/'chunks/unchanged.c'
            changed.write_text('#include "../generated.h"\n'+''.join(
                f'label_{pc:08X}:\n    ctx->pc = 0x{pc:08X}u;\n    cycle_block_prepaid = dolrecomp_block_can_precharge(ctx, 4u);\n'
                for pc in ENTRIES))
            unchanged.write_text('#include "../generated.h"\n/* untouched native body */\n')
            parent={'identity':{'ipl':'fixture'},'outputs':{str(p.relative_to(base)).replace('\\','/'):digest(p)
                for p in (generated/'generated.h',changed,unchanged)}}
            write_json(base/'firmware-native.json',parent)
            target=prepare_firmware(work,generated,firmware_identity(generated))
            self.assertEqual(prepare_firmware(work,generated,parent),target)
            result=firmware_identity(target)
            self.assertEqual(result['caller_services']['header_directory'],str(generated.resolve()))
            import json
            rows=json.loads((target/'chunk-sources.json').read_text())['sources']
            self.assertEqual(next(Path(r['path']) for r in rows if r['name'].endswith('/unchanged.c')),unchanged.resolve())
            self.assertNotEqual(next(Path(r['path']) for r in rows if r['name'].endswith('/changed.c')),changed.resolve())
            self.assertEqual(digest(changed),parent['outputs']['native/generated/chunks/changed.c'])
            original=unchanged.read_text();unchanged.write_text(original+'/* edited */')
            with self.assertRaisesRegex(ValueError,'source differs'):firmware_identity(target)
            unchanged.write_text(original)
            child=target/'chunks/changed.c';child.write_text(child.read_text()+'/* edited */')
            with self.assertRaisesRegex(ValueError,'source differs'):firmware_identity(target)

    def test_existing_native_provider_contracts_on_current_cpu_abi(self):
        compiler=Path('C:/msys64/mingw64/bin/gcc.exe')
        dependency=Path('G:/Temp/Codex/gcnllr/dependencies/recompcore/GXRuntime')
        overlay=Path('G:/Temp/Codex/gcnllr/recompcore-system/memory-ownership/include')
        if not compiler.is_file() or not (dependency/'include/core/cpu.h').is_file() or not overlay.is_dir():
            self.skipTest('Private pinned native CPU headers and compiler required')
        with tempfile.TemporaryDirectory(prefix='gcnllr-bios-services-') as temporary:
            out=Path(temporary);prepare(out);(out/'support.c').write_text(SUPPORT)
            env=dict(os.environ);env['PATH']=str(compiler.parent)+os.pathsep+env.get('PATH','')
            common=[str(compiler),'-std=c11','-O2','-ffp-contract=off','-Werror=implicit-function-declaration',
                    '-I'+str(out),'-I'+str(ROOT/'include'),'-I'+str(overlay),
                    '-I'+str(dependency/'include'),'-I'+str(dependency/'src/core')]
            sources=[out/'ipl_math.c',out/'ipl_gx.c',out/'ipl_font.c',out/'support.c',
                     ROOT/'src/firmware_services/bridge.c',ROOT/'src/recompcore/memory_access.c']
            fixture=Path('G:/Temp/Codex/gcnllr/recompcore-system/firmware-d32721f13694/complete-9d8c13de0cad/descrambled.bin')
            for name,spans in ((n,s) for n in ('math','gx','font','bridge','access','budget','writer') for s in (0,1)):
                with self.subTest(provider=name,spans=spans):
                    source=out/(name+'_contract.c')
                    if name in ('bridge','access','budget','writer'):
                        if name in ('bridge','budget') and not fixture.is_file():continue
                        source.write_text((ROOT/f'tests/test_firmware_services_{name}.c').read_text())
                    else:source.write_text(oracle_free((ROOT/f'tests/test_ipl_{name}.c').read_text()))
                    exe=out/(name+'.exe')
                    selected=sources[3:] if name=='writer' else sources
                    built=subprocess.run(common+[f'-DGCNLLR_FIRMWARE_SPANS={spans}']+list(map(str,selected))+[str(source),'-lm','-o',str(exe)],
                        env=env,text=True,capture_output=True,timeout=40)
                    self.assertEqual(built.returncode,0,built.stdout+built.stderr)
                    checked=subprocess.run([str(exe)]+([str(fixture)] if name in ('bridge','budget') else []),
                        env=env,text=True,capture_output=True,timeout=20)
                    self.assertEqual(checked.returncode,0,checked.stdout+checked.stderr)

    def test_hook_precedes_charge_and_rejects_interior_instruction(self):
        source='''#include "../generated.h"
label_8134D934:
    ctx->pc = 0x8134D934u;
    cycle_block_prepaid = dolrecomp_block_can_precharge(ctx, 4u);
label_813095A8:
    ctx->pc = 0x813095A8u;
    if (!cycle_block_prepaid) return;
'''
        prepared,entries=hook(source)
        self.assertEqual(entries,[0x8134D934])
        self.assertLess(prepared.index('if (gcn_firmware_services_call'),prepared.index('cycle_block_prepaid ='))
        self.assertEqual(prepared.count('gcn_firmware_services_call'),1)
        self.assertEqual(hook(prepared),(prepared,[]))


if __name__=='__main__':unittest.main()
