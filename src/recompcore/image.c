/* SPDX-License-Identifier: MIT */
#include "gcnllr/native_image.h"
#include "gcnllr/memory_access.h"
#include <string.h>
bool gcn_native_image_call(GcnNativeImage* image,CPUState* cpu) {
    if(!image || !cpu || !image->source || !image->dispatch || image->size<4 || (image->size&3) || (image->start&3) ||
       cpu->pc<image->start || (u64)cpu->pc>=(u64)image->start+image->size || (cpu->pc&3))return false;
    const bool physical=image->start<0x01800000u;
    if(physical && (cpu->msr&PPC_MSR_IR))return false;
    if(!image->verified) {
        image->verifications++;
        const u32 offset=physical ? image->start:image->start-0x80000000u;
        if(offset>cpu->ram_size || image->size>cpu->ram_size-offset) {image->rejections++;return false;}
        if(!gcn_native_memory_prepare_pointer(cpu->ram,cpu->ram_size,cpu->ram+offset,image->size,false))return false;
        const u32 entry=cpu->pc-image->start;
        const bool matches=image->instruction_guarded ?
            entry<=image->size-4 && read_be32(cpu->ram+offset+entry)==read_be32(image->source+entry):
            memcmp(cpu->ram+offset,image->source,image->size)==0;
        if(!matches){image->rejections++;return false;}
        image->verified=true;
    }
    if(!image->dispatch(cpu,cpu->pc))return false;
    image->calls++;return true;
}
void gcn_native_image_invalidate(GcnNativeImage* image,u32 address,u32 size) {
    if(!image || !size)return;
    const u32 start=image->start&0x1FFFFFFFu,offset=address&0x1FFFFFFFu;
    if((u64)offset<(u64)start+image->size && (u64)start<(u64)offset+size)image->verified=false;
}
