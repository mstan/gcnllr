/* SPDX-License-Identifier: MIT */
#include "cpu/native_code.h"
#include "cpu/aot_module.h"
#include <stdio.h>

static const GcnAotRange range = {0x80000C00u,0x80000D00u};
static u64 hash;
static u8 state;
static GcnAotModule module = {&range,&hash,&state,1};
static unsigned invalidations;
static int call(CPUState* cpu, u32 pc) {
    return gcn_aot_module_dispatchable(&module,cpu,pc,NULL);
}
static void invalidate(u32 address,u32 size) {
    ++invalidations;
    gcn_aot_module_invalidate(&module,address,size);
}
#define CHECK(condition) do { if (!(condition)) {fprintf(stderr,"FAIL line %d\n",__LINE__);return 1;} } while(0)

int main(void) {
    CPUState cpu;
    cpu_init(&cpu);
    hash = gcn_aot_fnv1a64(cpu.ram+0xC00,0x100);
    gcn_native_code_set_candidate(0xC00,0xD00,call,invalidate);
    gcn_native_code_reset();
    CHECK(gcn_native_code_try_candidate(&cpu,0xC00));
    unsigned before=invalidations;
    /* Mutable data elsewhere on the same page must not revoke verified code. */
    cpu.ram[0x40]=1;
    gcn_native_code_invalidate(0x80000040,4);
    CHECK(invalidations==before && gcn_native_code_try_candidate(&cpu,0xC00));
    /* Changed executable bytes must be rejected through every RAM alias. */
    cpu.ram[0xC00]=1;
    gcn_native_code_invalidate(0xC0000C00,4);
    CHECK(!gcn_native_code_try_candidate(&cpu,0xC00));
    cpu.ram[0xC00]=0;
    gcn_native_code_invalidate(0x00000C00,4);
    CHECK(gcn_native_code_try_candidate(&cpu,0xC00));
    CHECK(gcn_native_code_is_invalid(0xC00)); /* original fence was not cleared */
    CHECK(!gcn_native_code_try_candidate(&cpu,0x80000C00)); /* don't change guest PC namespace */
    gcn_native_code_set_candidate(0,0,NULL,NULL);
    cpu_free(&cpu);
    return 0;
}
