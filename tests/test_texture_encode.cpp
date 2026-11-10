// SPDX-License-Identifier: MIT
#include "../third_party/lle/runtime/native/gx/texture_encode.hpp"
#include <cstdio>
#include <cstdlib>

static void check(bool ok,const char* message) {
    if (!ok) { std::fprintf(stderr,"texture encode: %s\n",message);std::exit(1); }
}
int main() {
    std::vector<uint8_t> pixels(5*5*4);
    for (unsigned i=0;i<25;i++) {
        pixels[i*4]=uint8_t(i);pixels[i*4+1]=uint8_t(i+32);
        pixels[i*4+2]=uint8_t(i+64);pixels[i*4+3]=uint8_t(i+128);
    }
    const auto rgba=gcnllr::encode_native_copy(6,5,5,pixels,5,5);
    check(rgba.size()==256,"odd RGBA8 dimensions need four complete tiles");
    check(rgba[0]==128 && rgba[1]==0 && rgba[32]==32 && rgba[33]==64,"first AR/GB planes");
    check(rgba[64]==132 && rgba[65]==4 && rgba[66]==132 && rgba[67]==4,"right edge extends last pixel");
    check(rgba[128]==148 && rgba[129]==20 && rgba[192]==152 && rgba[193]==24,"bottom tile order");
    const auto ia=gcnllr::encode_native_copy(3,5,5,pixels,5,5);
    check(ia.size()==128 && ia[0]==128 && ia[1]==0 && ia[32]==132 && ia[33]==4,"IA8 tile layout");
    std::vector<uint8_t> color(8*8*4,255);
    for (unsigned i=0;i<64;i++) {color[i*4]=0xAB;color[i*4+1]=0xCD;color[i*4+2]=0xEF;color[i*4+3]=0x90;}
    const auto i4=gcnllr::encode_native_copy(0,8,8,color,8,8);
    const auto ia4=gcnllr::encode_native_copy(2,8,4,color,8,8);
    const auto rgb=gcnllr::encode_native_copy(4,4,4,color,8,8);
    const auto rgb5a3=gcnllr::encode_native_copy(5,4,4,color,8,8);
    check(i4.size()==32 && i4[0]==0xAA && i4[31]==0xAA,"packed intensity nibbles");
    check(ia4.size()==32 && ia4[0]==0x9A,"IA4 alpha/intensity order");
    check(rgb.size()==32 && rgb[0]==0xAE && rgb[1]==0x7D,"RGB565 big endian");
    check(rgb5a3.size()==32 && rgb5a3[0]==0x4A && rgb5a3[1]==0xCE,"RGB5A3 alpha form");
    check(gcnllr::encode_native_copy(0xE,4,4,color,8,8).empty(),"unsupported encoding rejects");
    check(gcnllr::encode_native_copy(6,0,1,color,8,8).empty(),"zero dimension rejects");
    check(gcnllr::encode_native_copy(6,UINT32_MAX,UINT32_MAX,color,8,8).empty(),"oversized output rejects");
    check(gcnllr::encode_native_copy(6,4,4,color,9,8).empty(),"truncated source rejects");
}
