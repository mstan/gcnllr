# SPDX-License-Identifier: MIT
"""Pinned, private serial adaptations of the maintained GPL software GX floor."""
from __future__ import annotations
import argparse
import hashlib
import json
from pathlib import Path
import re

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
PINS = {
    'src/gx.c': '959db012a8b4a72cacb184e4c1977b9ceaacfa3c20ca699f2a2a342d20524800',
    'src/gx_raster.c': '70fa60b2467eca8a6ef0e429b95ac6f60988aba1f5bb8c961fe3395325259875',
    'include/gx/gx_raster.h': '93c5eead76df686923f12d77bfbcf735198179db8bc2accc97e8abc32f01cfcd',
}

def sha(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()

def close(text: str, start: int, opening='{', closing='}') -> int:
    """Match C delimiters, excluding comments and quoted literals."""
    assert text[start] == opening
    level = 1
    at = start + 1
    while at < len(text):
        if text.startswith('//', at):
            at = text.find('\n', at)
            if at < 0: break
        elif text.startswith('/*', at):
            end = text.find('*/', at + 2)
            if end < 0: raise ValueError('Unclosed C comment')
            at = end + 2
        elif text[at] in ('"', "'"):
            quote = text[at]
            at += 1
            while at < len(text):
                if text[at] == '\\': at += 2
                elif text[at] == quote:
                    at += 1
                    break
                else: at += 1
        else:
            if text[at] == opening: level += 1
            elif text[at] == closing:
                level -= 1
                if not level: return at + 1
            at += 1
    raise ValueError('Unclosed C delimiter')

def function(text: str, name: str) -> tuple[int, int]:
    found = []
    for match in re.finditer(r'\b' + re.escape(name) + r'\s*\(', text):
        paren = text.index('(', match.start())
        end = close(text, paren, '(', ')')
        body = end
        while body < len(text) and text[body].isspace(): body += 1
        if body < len(text) and text[body] == '{':
            start = text.rfind('\n', 0, match.start()) + 1
            found.append((start, close(text, body)))
    if len(found) != 1: raise ValueError(f'Expected one definition of {name}: {len(found)}')
    return found[0]

def replace_function(text: str, name: str, replacement: str) -> str:
    first, last = function(text, name)
    return text[:first] + replacement + text[last:]

def adapt_tev_state(raster: str) -> str:
    """Latch both hardware banks at writes; restore normal inputs per pixel."""
    seam = 'static const u32* s_bp;    /* u32[256] BP register file (raw written values) */'
    if raster.count(seam) != 1: raise ValueError('Changed software BP declaration')
    raster = raster.replace(seam, seam + '''
/* BP E0-E7 selects one of two independent component-pair banks. Keep the
 * earlier bank even when both are written before the next draw. */
static u32 swgx_tev_words[2][8];''')
    first, last = function(raster, 'gx_raster_record_bp_write')
    record = raster[first:last]
    seam = '    GxBpWriteProv* p = &s_bp_prov[cmd];'
    if record.count(seam) != 1: raise ValueError('Changed software BP record seam')
    record = record.replace(seam, '''    if (cmd >= 0xe0u && cmd <= 0xe7u)
        swgx_tev_words[(value >> 23) & 1u][cmd - 0xe0u] = value;
''' + seam)
    raster = raster[:first] + record + raster[last:]
    first, last = function(raster, 'cfg_relevant_hash')
    hashed = raster[first:last]
    if hashed.count('    return h;') != 1: raise ValueError('Changed software cache hash seam')
    hashed = hashed.replace('    return h;', '''    /* The last BP command cannot identify the other retained bank. */
    for (u32 bank = 0; bank < 2; bank++) for (u32 slot = 0; slot < 8; slot++) {
        h ^= (u64)swgx_tev_words[bank][slot];
        h *= 1099511628211ULL;
    }
    return h;''')
    raster = raster[:first] + hashed + raster[last:]
    raster = replace_function(raster, 'tev_load_registers', '''static TColor swgx_tev_initial[4];
static void tev_load_registers(Tev* t) {
    for (u32 bank = 0; bank < 2; bank++) for (u32 num = 0; num < 4; num++) {
        u32 ra = swgx_tev_words[bank][num * 2];
        u32 bg = swgx_tev_words[bank][num * 2 + 1];
        TColor* color = bank ? &t->Konst[num] : &t->Reg[num];
        color->r = (s16)sext(bits(ra, 0, 11), 11);
        color->a = (s16)sext(bits(ra, 12, 11), 11);
        color->b = (s16)sext(bits(bg, 0, 11), 11);
        color->g = (s16)sext(bits(bg, 12, 11), 11);
    }
    memcpy(swgx_tev_initial, t->Reg, sizeof swgx_tev_initial);
}''')
    first, last = function(raster, 'tev_draw')
    draw = raster[first:last]
    seam = '    tev_stats_enter(0);'
    if draw.count(seam) != 1: raise ValueError('Changed software general TEV seam')
    draw = draw.replace(seam, '''    /* Pixel-local TEV intermediates must not become the next pixel's
     * configured register inputs (primary Software/Tev.cpp initial colors). */
    memcpy(t->Reg, swgx_tev_initial, sizeof swgx_tev_initial);
''' + seam)
    raster = raster[:first] + draw + raster[last:]
    first, last = function(raster, 'gx_raster_init')
    init = raster[first:last]
    seam = '    s_cpu = cpu; s_bp = bp; s_xf = xf;'
    if init.count(seam) != 1: raise ValueError('Changed software raster initialization')
    init = init.replace(seam, seam + '\n    memset(swgx_tev_words, 0, sizeof swgx_tev_words);')
    return raster[:first] + init + raster[last:]


def prepare(out: Path) -> dict:
    floor = ROOT / 'third_party/lle/runtime'
    inputs = {}
    contents = {}
    # Validate every donor before creating outputs.
    for leaf, expected in PINS.items():
        path = floor / leaf
        data = path.read_bytes()
        if sha(data) != expected: raise ValueError('Unknown software GX source: ' + str(path))
        inputs[leaf] = {'path': str(path), 'sha256': expected}
        contents[leaf] = data.decode('utf-8')
    gx = contents['src/gx.c']
    vertex = ('/* SPDX-License-Identifier: GPL-3.0-or-later\n'
              ' * Vertex sizing extracted from the pinned maintained gx.c.\n */\n' +
              gx[gx.index('static u32 rd32(const u8* p) {'):gx.index('static void gx_on_cp(')])
    raster = adapt_tev_state(contents['src/gx_raster.c'])
    for header in ('x86intrin.h', 'emmintrin.h', 'immintrin.h', 'windows.h'):
        raster = raster.replace('#include <' + header + '>', '/* serial adaptation: ' + header + ' */')
    raster = raster.replace('#include <direct.h>', '#include "platform.h"')
    raster = raster.replace('#include "cpu/native_code.h"', '#include "device.h"')
    raster = re.sub(r'__attribute__\s*\(\(target\("avx2"\)\)\)', '', raster)
    raster = replace_function(raster, 'gx_avx2_available', 'static int gx_avx2_available(void) {return 0;}')
    raster = replace_function(raster, 'debug_should_skip_draw', 'static int debug_should_skip_draw(void) {return 0;}')
    raster = replace_function(raster, 'gx_xf_audit_check',
        'static void gx_xf_audit_check(u8 index,const float* matrix) {(void)index;(void)matrix;}')
    first = raster.index('static int s_mt_threads =')
    _, last = function(raster, 'gx_mt_resolve')
    raster = raster[:first] + '''static int s_mt_threads = 1, s_mt_stats;
static u32 s_mt_min_area = 2048;
static u64 s_mt_forks, s_mt_serial_tris, s_mt_fork_tsc, s_mt_scan_tsc, s_mt_join_tsc;
static void gx_mt_resolve(void) {s_mt_threads = 1;}
''' + raster[last:]
    # Replace each fork/join branch by its existing scalar else body.
    forks = 0
    while True:
        match = re.search(r'if\s*\(s_mt_threads > 1 &&', raster)
        if not match: break
        body = raster.index('{', match.end())
        end = close(raster, body)
        tail = re.match(r'\s*else\s*\{', raster[end:])
        if not tail: raise ValueError('Changed software serial branch')
        scalar = end + tail.end() - 1
        last = close(raster, scalar)
        raster = raster[:match.start()] + raster[scalar:last] + raster[last:]
        forks += 1
    if forks != 2: raise ValueError('Changed software fork count')
    raster = replace_function(raster, 'efb_clear_rect', '''static void efb_clear_rect(void) {
    u32 ar=s_bp[0x4f],gb=s_bp[0x50];
    u32 color=((ar&255u)<<24)|((gb&0xffffu)<<8)|((ar&0xff00u)>>8);
    u8 cc[4];memcpy(cc,&color,4);
    int left=bits(s_bp[0x49],0,10),top=bits(s_bp[0x49],10,10);
    int right=clampi(left+bits(s_bp[0x4a],0,10),0,EFB_WIDTH-1);
    int bottom=clampi(top+bits(s_bp[0x4a],10,10),0,EFB_HEIGHT-1);
    for(int y=top;y<=bottom;y++)for(int x=left;x<=right;x++) {
        u32 off=(u32)y*EFB_WIDTH+(u32)x;
        if(s_bm_cu) {if(s_bm_au)SetPixelAlphaColor(off,cc);else SetPixelColorOnly(off,cc);}
        else if(s_bm_au)SetPixelAlphaOnly(off,cc[ALP_C]);
        if(s_zt_upd)SetPixelDepth(off,s_bp[0x51]);
    }
}''')
    raster = replace_function(raster, 'gx_raster_efb_copy', (HERE/'copy.inc').read_text(encoding='utf-8'))
    seam = '    } else if (fmt == 4) {                        /* RGB565 */'
    if raster.count(seam) != 1: raise ValueError('Changed software texture format seam')
    raster = raster.replace(seam, '''    } else if (fmt == 13) { /* Z16: high then middle depth byte, big-endian. */
        for(int i=0;i<16;i++){dst[i*2]=px[i].r;dst[i*2+1]=px[i].g;}
''' + seam)
    names = set(re.findall(r'\b(simd_\w+|\w+_avx2)\s*\(', raster))
    for name in sorted(names):
        raster = replace_function(raster, name, '')
    code_only = re.sub(r'/\*.*?\*/|//[^\n]*', '', raster, flags=re.S)
    if re.search(r'\b(?:__m128i|__m256i|_mm\w*|HANDLE|WINAPI|WaitOnAddress|CreateThread)\b', code_only):
        raise ValueError('Serial adaptation left a platform-dependent operation')
    raster = raster.replace('static int trap_once(int* flag, const char* what) {',
        'static int trap_once(int* flag, const char* what) {\n    swgx_fail(what);')
    raster = raster.replace('#define TRAPF(field, fmt, ...) do { \\',
        '#define TRAPF(field, fmt, ...) do { \\\n    swgx_fail("Unsupported software raster state: " fmt); \\')
    # Pixel storage is format-dependent; do not reinterpret the raw EFB plane.
    raster += '''
u32 swgx_color(u32 x,u32 y) {
    build_efb_cfg();u32 rgba=GetPixelColor(y*EFB_WIDTH+x);
    return (rgba>>8)|(rgba<<24);
}
u32 swgx_depth(u32 x,u32 y) {build_efb_cfg();return GetPixelDepth(y*EFB_WIDTH+x);}
'''
    header = contents['include/gx/gx_raster.h'].replace('#include "cpu/cpu.h"', '#include "device.h"')
    outputs = {'gx_raster.c': raster, 'vertex.inc': vertex, 'gx/gx_raster.h': header,
        'gx/gx.h': '''/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "device.h"
const u8* gcn_gx_tmem(void);
u64 gcn_gx_frame_count(void);
u64 gcn_gx_xfb_pub_count(void);
u32 gcn_gx_current_dl(void);
void gcn_gx_state_audit_dump(void);
void gcn_gx_xfb_write_begin(void);
void gcn_gx_xfb_write_end(void);
void gcn_gx_xfb_hash_feed(const u8*,u32,u32,u32);
void gcn_gx_xfb_dump_feed(const u8*,u32,u32,u32);
void gcn_gx_xfb_hash_publish_done(void);
'''}
    out.mkdir(parents=True, exist_ok=True)
    manifest = {'provider': 'software-gx-abi10-serial-eager-v1', 'sources': inputs, 'outputs': {},
        'adaptation_sources': {str(p): sha(p.read_bytes()) for p in sorted(HERE.glob('*')) if p.is_file()},
        'qualification': 'private source adaptation; compile and observable contracts must be checked'}
    for leaf, text in outputs.items():
        path = out / leaf
        path.parent.mkdir(parents=True, exist_ok=True)
        data = text.encode('utf-8')
        if not path.exists() or path.read_bytes() != data: path.write_bytes(data)
        manifest['outputs'][leaf] = {'path': str(path), 'sha256': sha(data)}
    (out/'identity.json').write_text(json.dumps(manifest, indent=2)+'\n', encoding='utf-8')
    return manifest

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, required=True)
    print(json.dumps(prepare(parser.parse_args().out.resolve())))
