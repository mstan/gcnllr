# SPDX-License-Identifier: MIT
"""Owned synthetic ISA input exercises generation, provenance and build selection."""
import copy
import json
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'tools'))
import native_dol
import native_graphics as graphics
import native_rels
from common import digest


# This is our tiny add-one fixture, not extracted title code. Its base differs
# from the pinned donor's layout to exercise metadata-based chunk selection.
BODY='''#include "../generated.h"

void func_81000000(CPUState* ctx_param) {
    CPUState* ctx=ctx_param;
    bool cycle_block_prepaid=false;
label_81000000:
    cycle_block_prepaid = dolrecomp_block_can_precharge(ctx, 2u);
    ctx->downcount -= cycle_block_prepaid ? 2u : 1u;
    // 81000000: addi r3, r3, 1
    ctx->gpr[3] = ctx->gpr[3] + 1u;
    // 81000004: blr
    {
        u32 target = ctx->lr & ~3u;
        bool ctr_ok = true;
        bool cr_ok = true;
        if (ctr_ok && cr_ok) {
            ctx->pc = target;
            goto return_dispatch_81000000;
        }
    }
return_dispatch_81000000:
    switch(ctx->pc) {
    case 0x81000000u: goto label_81000000;
    default: return;
    }
}
'''

# Owned compiler-ABI fixture: save r31, then return, with precise external
# entry and optional-prepaid metadata in the original generated-C dialect.
HELPER='''
label_81000100:
    ctx->pc = 0x81000100u;
    if (!cycle_block_prepaid && !dolrecomp_charge_precise(ctx, 1u, 0x81000100u)) return;
    ctx->cycle_observation_suffix = cycle_block_prepaid ? 1u : 0u;
    // 81000100: stw     r31, -4(r11)
    {
        u32 ea = ctx->gpr[11] + (u32)(s32)(-4);
        mem_write32(ctx, ea, (u32)ctx->gpr[31]);
    }

    if (cycle_block_prepaid &&
        ctx->cycle_deadline_budget > 0 &&
        (s64)ctx->cycle_observation_suffix > ctx->cycle_deadline_budget) {
        ctx->downcount += (s64)ctx->cycle_observation_suffix;
        cycle_block_prepaid = false;
    }
bwslow_77_0: ;
label_81000104:
    ctx->pc = 0x81000104u;
    if (!cycle_block_prepaid && !dolrecomp_charge_precise(ctx, 1u, 0x81000104u)) return;
    // 81000104: blr
    {
        u32 target = ctx->lr & ~3u;
        bool ctr_ok = true;
        bool cr_ok = true;
        if (ctr_ok && cr_ok) {
            ctx->pc = target;
            goto return_dispatch_81000000;
        }
    }
bwend_77: ;
'''


class NativeGraphics(unittest.TestCase):
    def setUp(self):
        self.temp=tempfile.TemporaryDirectory(prefix='native-graphics-contract-')
        self.addCleanup(self.temp.cleanup)
        self.root=Path(self.temp.name);self.composite=self.root/'composite'
        self.originals=self.composite/'chunks_dol';self.originals.mkdir(parents=True)
        self.name='chunk_0000_text0_81000000.c';self.source=self.originals/self.name
        self.source.write_text(BODY,encoding='utf-8',newline='\n')
        (self.composite/'generated.h').write_text('/* owned fixture */\n')
        self.producer=self.root/'producer.json'
        self.producer.write_text(json.dumps({'final_digest':native_dol.tree_digest(native_dol.inventory(self.composite))}))
        self.plan=self.root/'operations.json';self.dol_sha='a'*64
        self.data={'schema':1,'chunk_bytes':0x4000,'dol_sha256':self.dol_sha,
            'lowerer_sha256':digest(graphics.BACKEND),'runtime_sha256':digest(graphics.RUNTIME),
            'kernel_sha256':digest(graphics.KERNEL),'source_chunks':{self.name:digest(self.source)},
            'functions':[{'name':'FixtureAddOne','entry':0x81000000,'ranges':[[0x81000000,0x81000008]],'indirect':{}}]}
        self.save_plan()

    def save_plan(self):self.plan.write_text(json.dumps(self.data),encoding='utf-8')

    def test_original_and_transaction_generations_are_distinct_and_immutable(self):
        out=self.root/'native'
        receipt=native_dol.prepare(self.composite,out,self.producer,graphics_plan=self.plan,dol_sha256=self.dol_sha)
        adapted=self.source.read_text();generated=out/'graphics/native_gx_gen.inc'
        self.assertIn('g3 = g3 + 1u;',generated.read_text())
        self.assertIn('#if GCNLLR_NATIVE_GRAPHICS_TRANSACTIONS',adapted)
        self.assertIn('if (bluewake_native_gx_81000000(ctx))',adapted)
        self.assertIn('ctx->gpr[3] = ctx->gpr[3] + 1u;',adapted)
        self.assertEqual((out/'original'/self.name).read_text(),BODY)
        native_dol.verify(receipt,out)
        self.assertEqual(receipt,native_dol.prepare(self.composite,out,self.producer,
            graphics_plan=self.plan,dol_sha256=self.dol_sha))
        with self.assertRaisesRegex(ValueError,'selection'):native_dol.prepare(self.composite,out,self.producer)
        # Build-time floor from the same preserved input needs no extra kernel.
        plain=self.root/'plain';(plain/'chunks_dol').mkdir(parents=True)
        (plain/'chunks_dol'/self.name).write_text(BODY,encoding='utf-8',newline='\n')
        (plain/'generated.h').write_bytes((self.composite/'generated.h').read_bytes())
        floor=native_dol.prepare(plain,self.root/'floor',self.producer)
        self.assertNotIn('native_graphics',floor)
        self.assertNotIn('bluewake_native_gx',(plain/'chunks_dol'/self.name).read_text())

    def test_source_and_dol_mismatch_fail_before_mutating_originals(self):
        before=self.source.read_bytes()
        with self.assertRaisesRegex(ValueError,'original DOL'):
            native_dol.prepare(self.composite,self.root/'wrong',self.producer,
                graphics_plan=self.plan,dol_sha256='b'*64)
        self.data['source_chunks'][self.name]='b'*64;self.save_plan()
        with self.assertRaisesRegex(ValueError,'attested plan'):
            native_dol.prepare(self.composite,self.root/'changed',self.producer,
                graphics_plan=self.plan,dol_sha256=self.dol_sha)
        self.assertEqual(before,self.source.read_bytes())
        self.assertFalse((self.root/'changed/module-system.json').exists())

    def test_kernel_original_and_plan_tampering_are_rejected(self):
        out=self.root/'adapted'
        receipt=native_dol.prepare(self.composite,out,self.producer,graphics_plan=self.plan,dol_sha256=self.dol_sha)
        for path in (out/'graphics/native_gx_gen.inc',out/'graphics/native_gx_run.h',
                     out/'original'/self.name,self.plan):
            with self.subTest(path=path):
                before=path.read_bytes();path.write_bytes(before+b' ')
                try:
                    with self.assertRaises(ValueError):native_dol.verify(receipt,out)
                finally:path.write_bytes(before)

    def test_invalid_metadata_cannot_select_ambiguous_or_unsafe_entries(self):
        original=copy.deepcopy(self.data)
        for kind in ('duplicate','unaligned','outside','path','backend'):
            self.data=copy.deepcopy(original)
            if kind=='duplicate':self.data['functions']*=2
            elif kind=='unaligned':self.data['functions'][0]['entry']+=1
            elif kind=='outside':self.data['functions'][0]['entry']+=0x100
            elif kind=='path':self.data['source_chunks']={'../escape.c':'a'*64}
            else:self.data['lowerer_sha256']='0'*64
            self.save_plan()
            with self.subTest(kind=kind),self.assertRaises(ValueError):graphics.read_plan(self.plan,self.dol_sha)

    def test_attachment_only_links_selected_native_provider(self):
        out=self.root/'adapted'
        receipt=native_dol.prepare(self.composite,out,self.producer,graphics_plan=self.plan,dol_sha256=self.dol_sha)
        policy=native_rels.memory_policy('guarded');glue=self.root/'rel'
        selected=native_rels.module_attachment(glue,policy,receipt['native_graphics'])
        floor=native_rels.module_attachment(glue,policy)
        self.assertIn('GCNLLR_NATIVE_GRAPHICS_TRANSACTIONS=1',selected)
        self.assertIn((out/'graphics/native_graphics.c').as_posix(),selected)
        self.assertNotIn('native_graphics.c',floor)
        self.assertNotIn('GCNLLR_NATIVE_GRAPHICS_TRANSACTIONS',floor)

    def test_receipt_cannot_drop_kernel_or_relabel_hooks(self):
        out=self.root/'adapted'
        receipt=native_dol.prepare(self.composite,out,self.producer,graphics_plan=self.plan,dol_sha256=self.dol_sha)
        for kind in ('output','entry','chunk'):
            changed=copy.deepcopy(receipt['native_graphics'])
            if kind=='output':del changed['outputs']['native_graphics.c']
            elif kind=='entry':changed['operations'][0]['entry']+=4
            else:changed['operations'][0]['chunk']='chunk_0001_text0_82000000.c'
            with self.subTest(kind=kind),self.assertRaises(ValueError):graphics.verify(changed)

    def test_abi_tail_rejects_extra_architectural_and_precharge_effects(self):
        replay=graphics.ReplayGen(self.root)
        def recognize(body):
            with patch.object(replay,'chunk',return_value=SimpleNamespace(main=body,start=0x81000000)):
                return replay.precise_gpr_tail(0x81000100)
        self.assertEqual(recognize(HELPER),(31,'stw'))
        mutations=[
            HELPER.replace('        mem_write32','        ctx->gpr[3] ^= 1u;\n        mem_write32'),
            HELPER.replace('    ctx->pc = 0x81000100u;',
                '    cycle_block_prepaid = true;\n    ctx->downcount -= 99u;\n    ctx->pc = 0x81000100u;'),
            HELPER.replace('        u32 target =','        ctx->msr = 0u;\n        u32 target ='),
            HELPER.replace('(u32)(s32)(-4)','(u32)(s32)(-8)'),
        ]
        for index,body in enumerate(mutations):
            with self.subTest(index=index):self.assertIsNone(recognize(body))


if __name__=='__main__':unittest.main()
