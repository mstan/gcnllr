// SPDX-License-Identifier: MIT
#include "../third_party/lle/runtime/native/gx/retail_command.hpp"
#include <array>
#include <cstdio>
#define GCNLLR_GX_ONE_COPY 1
#include "../third_party/lle/runtime/native/gx/native_retail.hpp"

static const auto stride=[](uint8_t fmt){return fmt==3?12u:4u;};
static std::vector<uint8_t> decoded;
extern "C" uint32_t gcnllr_aurora_retail_process(const uint8_t* bytes,uint32_t size) {
    uint32_t used=0;
    while(used<size) {
        const uint32_t length=gcnllr::retail_command_size(bytes+used,size-used,stride);
        if(!length)break;
        decoded.insert(decoded.end(),bytes+used,bytes+used+length);used+=length;
    }
    return used;
}
extern "C" void gcnllr_aurora_retail_finish() {}
extern "C" uint32_t gcnllr_aurora_retail_required(const uint8_t* bytes,uint32_t size) {
    return gcnllr::retail_command_required(bytes,size,stride);
}

static bool check_split_ingress() {
    const std::array<uint8_t,25> stream{
        8,0x50,0,0,2,0,
        0x10,0,1,0x10,0x1a,1,2,3,4,5,6,7,8,
        0x93,0,0,
        0x48,0,0};
    const std::array<size_t,7> boundaries{0,6,19,22,23,24,25};
    for(size_t split=1;split<stream.size();++split) {
        size_t copied=0;
        for(size_t i=1;i<boundaries.size();++i)
            if(boundaries[i-1]<split && split<boundaries[i])copied=boundaries[i]-boundaries[i-1];
        gcnllr::NativeRetailFrontend frontend;decoded.clear();
        if(!frontend.write_fifo({stream.data(),split}) || !frontend.flush() ||
           !frontend.write_fifo({stream.data()+split,stream.size()-split}) || !frontend.flush() ||
           frontend.pending_fifo_size() || decoded.size()!=stream.size() ||
           !std::equal(stream.begin(),stream.end(),decoded.begin()) ||
           frontend.copied_bytes()!=copied || frontend.borrowed_bytes()!=stream.size()-copied)return false;
    }
    return true;
}

int main() {
    const std::array<uint8_t,6> cp{8,0x50,0,0,2,0};
    for(unsigned n=0;n<cp.size();n++)if(gcnllr::retail_command_size(cp.data(),n,stride))return 1;
    if(gcnllr::retail_command_size(cp.data(),6,stride)!=6)return 2;
    std::array<uint8_t,64> draw{0x93,0,4};
    if(gcnllr::retail_command_size(draw.data(),50,stride) ||
       gcnllr::retail_command_size(draw.data(),51,stride)!=51)return 3;
    draw={0x93,0,0};if(gcnllr::retail_command_size(draw.data(),3,stride)!=3)return 4;
    draw={0x10,0,2,0x10,0x1a};
    if(gcnllr::retail_command_size(draw.data(),16,stride) ||
       gcnllr::retail_command_size(draw.data(),17,stride)!=17)return 5;
    draw={0x88};try {gcnllr::retail_command_size(draw.data(),64,stride);return 6;}catch(const std::runtime_error&){}
    if(!check_split_ingress())return 7;
    puts("retail framing: incomplete CP/XF/draw input, live format, zero count and unsupported opcode pass");
}
