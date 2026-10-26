/* SPDX-License-Identifier: MIT */
#include "gcnllr/native_image.h"
#include "generated.h"
unsigned gcn_apploader_instruction_miss;
static int dispatch(CPUState* cpu,u32 pc) {
    gcn_apploader_instruction_miss=0;
    const int executed=dolrecomp_call(cpu,pc);
    return executed && !gcn_apploader_instruction_miss;
}
#include "apploader_identity.h"
static GcnNativeImage images[]={GCN_APPLOADER_IMAGE_INITIALIZERS};
GcnNativeImage* gcn_native_apploader_images(u32* count) {
    *count=sizeof(images)/sizeof(images[0]);return images;
}
