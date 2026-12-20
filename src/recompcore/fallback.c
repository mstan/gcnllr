/* SPDX-License-Identifier: MIT */
#include "gcnllr/recompcore_fallback.h"
#include "gcnllr/memory_access.h"
#define DOLRECOMP_TYPES_H
#include "frontend/decoder.h"
#include "backend/ppc_cycles.h"
#define DR_INTERPRETER_CHARGE(cpu,count) ((cpu)->downcount-=(count))

/* The shared semantics use the caller's actual CPUState. Its memory helpers
 * retain the machine's ownership, MMIO, reservation and invalidation hooks. */
#define DR_INTERPRETER_READ8(cpu,ea,cia) mem_read8(cpu,ea)
#define DR_INTERPRETER_READ16(cpu,ea,cia) mem_read16(cpu,ea)
#define DR_INTERPRETER_READ32(cpu,ea,cia) mem_read32(cpu,ea)
#define DR_INTERPRETER_READ64(cpu,ea,cia) mem_read64(cpu,ea)
#define DR_INTERPRETER_WRITE8(cpu,ea,value,cia) mem_write8(cpu,ea,value)
#define DR_INTERPRETER_WRITE16(cpu,ea,value,cia) mem_write16(cpu,ea,value)
#define DR_INTERPRETER_WRITE32(cpu,ea,value,cia) mem_write32(cpu,ea,value)
#define DR_INTERPRETER_WRITE64(cpu,ea,value,cia) mem_write64(cpu,ea,value)

static void fallback_icbi(CPUState* cpu,u32 address) {
    ppc_cache_control(cpu,PPC_CACHE_ICBI,address,cpu->pc);
}
static void fallback_dcbz(CPUState* cpu,u32 address,u32 cia) {
    (void)cia;
    address&=~31u;
    /* Resolve ownership for the full line before publishing the first word.
     * Scalar helpers still own aliases, reservations and journal updates. */
    u8* line=get_ram_ptr(cpu,address,32,NULL);
    if(line && !gcn_native_memory_prepare_pointer(cpu->ram,cpu->ram_size,line,32,true))return;
    for(u32 i=0;i<32u;i+=4u)mem_write32(cpu,address+i,0);
}
static void fallback_fp_unavailable(CPUState* cpu,u32 cia) {
    ppc_take_exception(cpu,PPC_EXC_FP_UNAVAILABLE,PPC_VECTOR_FP_UNAVAILABLE,cia,0);
}
#define DR_INTERPRETER_ICBI fallback_icbi
#define DR_INTERPRETER_DCBZ fallback_dcbz
#define DR_INTERPRETER_FP_UNAVAILABLE fallback_fp_unavailable
#include "powerpc/interpreter.inc"

bool gcn_native_fallback_instruction(CPUState* cpu,GcnNativeFallback* fallback,u32 raw,u32 cia) {
    if(!cpu || !fallback)return false;
    PPCInst instruction=ppc_decode(raw,cia);
    const bool result=dr_ppc_interpret_decoded(cpu,&instruction)!=0;
    if(result)fallback->instructions++;
    return result;
}
bool gcn_native_fallback_step(CPUState* cpu,GcnNativeFallback* fallback) {
    if(!cpu || !fallback)return false;
    /* There is no precharged compiled tail during a single interpreted step. */
    cpu->cycle_observation_suffix=0;
    const u32 cia=cpu->pc;
    const u32 raw=mem_read32(cpu,cia);
    if(cpu->exception)return true;
    return gcn_native_fallback_instruction(cpu,fallback,raw,cia);
}
