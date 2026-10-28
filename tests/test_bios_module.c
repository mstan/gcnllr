/* SPDX-License-Identifier: MIT
 * Native loader/storage contract. No guest instruction is executed. */
#include "gcnllr/native_module.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static bool caller(CPUState* cpu,u32 address){(void)cpu;(void)address;return false;}
static bool boundary(void* owner,CPUState* cpu,u32 address){(void)owner;(void)cpu;(void)address;return false;}
int main(int argc,char** argv) {
    assert(argc==3 && strlen(argv[2])==64);
    const char* wrong="0000000000000000000000000000000000000000000000000000000000000000";
    assert(strcmp(argv[2],wrong));
    assert(!gcn_native_module_open_bios(argv[1],wrong));
    assert(!gcn_native_module_open(argv[1],"GCNIPL")); /* No title code, even with a matching ID. */
    GcnNativeModule* module=gcn_native_module_open_bios(argv[1],argv[2]);assert(module);
    CPUState* cpu=gcn_native_module_cpu(module);assert(cpu && cpu->ram && cpu->ram_size==0x1800000u);
    /* Neither storage creation nor module loading may seed a boot snapshot. */
    for(u32 i=0;i<cpu->ram_size;i++)assert(cpu->ram[i]==0);
    assert(gcn_native_module_memory(module,NULL,NULL));
    assert(gcn_native_module_firmware_bind(module,argv[2],caller,boundary,NULL));
    cpu->pc=0x81200000u;assert(gcn_native_module_firmware_call(module)==0); /* Real apploader owns this arena. */
    cpu->pc=0x01200000u;assert(gcn_native_module_firmware_call(module)==0);
    cpu->pc=0xFFF00101u;assert(gcn_native_module_firmware_call(module)==-1);
    cpu->pc=0xFFF00100u;cpu->ram_size=0x2000000u;
    assert(gcn_native_module_firmware_call(module)==-1);cpu->ram_size=0x1800000u;
    assert(gcn_native_module_firmware_calls(module)==0 && gcn_native_module_firmware_turns(module)==0);
    gcn_native_module_close(module);
    puts("BIOS native loader/storage/coverage guards passed; zero guest dispatches");return 0;
}
