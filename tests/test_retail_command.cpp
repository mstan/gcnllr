// SPDX-License-Identifier: MIT
#include "../third_party/lle/runtime/native/gx/retail_command.hpp"
#include <array>
#include <cstdio>
int main() {
    const auto stride=[](uint8_t fmt){return fmt==3?12u:4u;};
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
    puts("retail framing: incomplete CP/XF/draw input, live format, zero count and unsupported opcode pass");
}
