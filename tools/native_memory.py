# SPDX-License-Identifier: MIT
"""Inline memory adapter preserving the canonical bus outcomes."""
from pathlib import Path

def template(value: str) -> str:
    """Undo Python function indentation in multiline C templates only."""
    lines=value.splitlines(keepends=True)
    return lines[0]+''.join(line[4:] if line.startswith('    ') else line for line in lines[1:])

def put(path: Path, content: str) -> None:
    if not path.is_file() or path.read_text(encoding='utf-8')!=content:
        path.write_text(content,encoding='utf-8')

def prepare(o:Path):
    s=template('''/* SPDX-License-Identifier: GPL-3.0-or-later
     * Inline ordinary MEM1; retain the canonical bus for mirrors/devices and all
     * code invalidation, write observers and reservation semantics.
     * Deferred observation structure adapted from the pinned BlueWake
     * cmake/composite/gather_pipe.h BW_ACCESS_AT/BW_ACCESS_ATO interfaces. */
    #ifndef GCN_DONOR_MEMORY_H
    #define GCN_DONOR_MEMORY_H
    #include "gcn_donor_cpu.h"
    #include "cpu/native_code.h"
    #include "memory/memory.h"
    #include "debug/rings.h"
    #include <string.h>
    #if defined(__GNUC__) || defined(__clang__)
    #define GCN_ACCESS_INLINE static inline __attribute__((always_inline))
    #define GCN_ACCESS_LIKELY(x) __builtin_expect(!!(x),1)
    #elif defined(_MSC_VER)
    #define GCN_ACCESS_INLINE static __forceinline
    #define GCN_ACCESS_LIKELY(x) (x)
    #else
    #define GCN_ACCESS_INLINE static inline
    #define GCN_ACCESS_LIKELY(x) (x)
    #endif
    static inline bool gcn_donor_plain(const CPUState*c,u32 a,u32 n) {
     return c->ram && n<=c->ram_size && (u32)(a-GC_RAM_BASE)<=c->ram_size-n;
    }
    static inline bool gcn_donor_plain_store(const CPUState*c,u32 a,u32 n) {
     return gcn_donor_plain(c,a,n) && !c->reserve_valid && !gcn_watch_len;
    }
    ''')
    for bits in (8,16,32,64):
     n=bits//8;typ='u'+str(bits)
     read='c->ram[a-GC_RAM_BASE]' if n==1 else f'read_be{bits}(c->ram+(a-GC_RAM_BASE))'
     store='c->ram[a-GC_RAM_BASE]=v;' if n==1 else f'write_be{bits}(c->ram+(a-GC_RAM_BASE),v);'
     s+=template(f'''GCN_ACCESS_INLINE {typ} gcn_donor_read{bits}(CPUState*c,u32 a) {{
     if(GCN_ACCESS_LIKELY(gcn_donor_plain(c,a,{n})))return {read};
     return mem_read{bits}_legacy(c,a);
    }}
    GCN_ACCESS_INLINE void gcn_donor_write{bits}(CPUState*c,u32 a,{typ} v) {{
     if(GCN_ACCESS_LIKELY(gcn_donor_plain(c,a,{n}))) {{
      if(gcn_watch_len)gcn_ring_watch_check(a,v,{n},c->pc);
      if(c->reserve_valid && gcn_reservation_hit(c->reserve_addr,a))c->reserve_valid=false;
      gcn_native_code_note_store(a,{n});
      {store}
      return;
     }}
     mem_write{bits}_legacy(c,a,v);
    }}
    ''')
     # The generated prepaid block already checked its whole deadline. Ordinary
     # RAM does not change that deadline or observe the intermediate PC/suffix.
     # Observed writes, reservations and non-RAM accesses publish both before
     # entering the maintained bus. Native-code dirtiness is always retained.
     s+=template(f'''GCN_ACCESS_INLINE {typ} bw_read{bits}_ato(bool*ool,CPUState*c,u32 pc,u32 suffix,u32 a) {{
     if(GCN_ACCESS_LIKELY(gcn_donor_plain(c,a,{n})))return gcn_donor_read{bits}(c,a);
     *ool=true;c->pc=pc;gcn_donor_timing.cycle_observation_suffix=suffix;
     return mem_read{bits}_legacy(c,a);
    }}
    GCN_ACCESS_INLINE void bw_write{bits}_ato(bool*ool,CPUState*c,u32 pc,u32 suffix,u32 a,{typ} v) {{
     if(GCN_ACCESS_LIKELY(gcn_donor_plain_store(c,a,{n}))) {{gcn_donor_write{bits}(c,a,v);return;}}
     *ool=true;c->pc=pc;gcn_donor_timing.cycle_observation_suffix=suffix;
     gcn_donor_write{bits}(c,a,v);
    }}
    GCN_ACCESS_INLINE {typ} bw_read{bits}_at(CPUState*c,u32 pc,u32 suffix,u32 a) {{
     bool ool=false;return bw_read{bits}_ato(&ool,c,pc,suffix,a);
    }}
    GCN_ACCESS_INLINE void bw_write{bits}_at(CPUState*c,u32 pc,u32 suffix,u32 a,{typ} v) {{
     bool ool=false;bw_write{bits}_ato(&ool,c,pc,suffix,a,v);
    }}
    ''')
    for bits in (8,16,32,64):s+=f'#undef mem_read{bits}\n#undef mem_write{bits}\n#define mem_read{bits}(c,a) gcn_donor_read{bits}(c,a)\n#define mem_write{bits}(c,a,v) gcn_donor_write{bits}(c,a,v)\n'
    s+='#endif\n'
    p=o/'gcn_donor_memory.h'
    if not p.is_file() or p.read_text()!=s:put(p,s)


if __name__=='__main__':
    import argparse
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out',type=Path,required=True,help='Private output directory')
    args=parser.parse_args()
    args.out.mkdir(parents=True,exist_ok=True)
    prepare(args.out)
