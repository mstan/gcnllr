/* SPDX-License-Identifier: MIT */
#include "gcnllr/native_image.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
static int native(CPUState* c,u32 pc) {assert(c->pc==pc);c->pc+=4;return 1;}
int main(void) {
    const u8 source[8]={1,2,3,4,5,6,7,8};u8 ram[0x100]={0};
    CPUState cpu={0};cpu.ram=ram;cpu.ram_size=sizeof(ram);cpu.pc=0x80000040;
    GcnNativeImage image={0x80000040,8,source,native};
    assert(!gcn_native_image_call(&image,&cpu) && !image.verified && !image.calls);
    for(u32 i=0;i<8;i++)ram[0x40+i]=source[i];
    assert(gcn_native_image_call(&image,&cpu) && cpu.pc==0x80000044 && image.calls==1);
    gcn_native_image_invalidate(&image,0x1000,32);assert(image.verified);
    gcn_native_image_invalidate(&image,0xC0000040,32);assert(!image.verified);
    ram[0x41]^=1;assert(!gcn_native_image_call(&image,&cpu) && image.calls==1);
    ram[0x41]^=1;assert(gcn_native_image_call(&image,&cpu) && image.calls==2);
    cpu.pc=0x40;assert(!gcn_native_image_call(&image,&cpu)); /* No invented PC alias. */
    GcnNativeImage physical={0x40,8,source,native};
    cpu.msr=PPC_MSR_IR;assert(!gcn_native_image_call(&physical,&cpu));
    cpu.msr=0;assert(gcn_native_image_call(&physical,&cpu) && cpu.pc==0x44);
    cpu.msr=PPC_MSR_IR;assert(!gcn_native_image_call(&physical,&cpu));
    puts("native image: real RAM identity, native entry, invalidation and alias rejection passed");return 0;
}
