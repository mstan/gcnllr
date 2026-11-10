// SPDX-License-Identifier: MIT
#include "../third_party/lle/runtime/native/gx/retail_vertex_plan.hpp"
#include <cstdio>
#include <vector>
#define CHECK(x) do {if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main() {
    using gcnllr::RetailVertexPlan;
    std::array<uint32_t,32> sizes{},strides{};
    for(unsigned i=0;i<strides.size();++i)strides[i]=1+i*7;
    auto stride=[&](unsigned a){return strides[a];};
    RetailVertexPlan direct;direct.direct(14);
    direct.accumulate(nullptr,14*4096,4096,true,stride,sizes);
    for(auto n:sizes)CHECK(n==0); // No index bytes exist or need reading.
    uint32_t seed=19;
    auto random=[&](){seed=seed*1664525u+1013904223u;return seed;};
    for(bool be:{false,true})for(unsigned trial=0;trial<250;++trial) {
        RetailVertexPlan plan;
        plan.direct(1);plan.index(9,2,1);plan.direct(4);plan.index(10,1,3);
        plan.index(0,1,1,false);plan.direct(2);plan.index(13,2,3);
        const unsigned count=random()%200;std::vector<uint8_t> data;
        std::array<uint32_t,32> expected{};
        for(unsigned v=0;v<count;++v) {
            data.push_back(uint8_t(random()));
            auto value=[&](unsigned attr,unsigned width) {
                const uint32_t n=random()&(width==1?255u:65535u);
                if(width==2 && be)data.push_back(uint8_t(n>>8));
                data.push_back(uint8_t(n));
                if(width==2 && !be)data.push_back(uint8_t(n>>8));
                if((n+1)*strides[attr]>expected[attr])expected[attr]=(n+1)*strides[attr];
            };
            value(9,2);data.insert(data.end(),4,0x5a);
            value(10,1);value(10,1);value(10,1);
            data.push_back(uint8_t(random()));data.insert(data.end(),2,0xa5);
            value(13,2);value(13,2);value(13,2);
        }
        CHECK(data.size()==size_t(count)*plan.stride());
        sizes.fill(0);plan.accumulate(data.data(),data.size(),count,be,stride,sizes);
        CHECK(sizes==expected);
        sizes[9]=UINT32_MAX;plan.accumulate(data.data(),data.size(),count,be,stride,sizes);
        CHECK(sizes[9]==UINT32_MAX); // Extents union across an owned draw batch.
        if(count) {
            bool rejected=false;
            try {plan.accumulate(data.data(),data.size()-1,count,be,stride,sizes);}
            catch(const std::runtime_error&){rejected=true;}
            CHECK(rejected);
        }
    }
    RetailVertexPlan wide;wide.index(9,2,1);
    const uint8_t maximum[]={255,255};sizes.fill(0);strides[9]=255;
    wide.accumulate(maximum,2,1,true,stride,sizes);CHECK(sizes[9]==65536u*255u);
    strides[9]=UINT32_MAX;bool rejected=false;
    try {wide.accumulate(maximum,2,1,true,stride,sizes);}catch(const std::runtime_error&){rejected=true;}
    CHECK(rejected);
    std::puts("Native vertex plans: direct bypass, mixed 8/16-bit indices, NBT3, both endian orders, extents, bounds and overflow pass");
}
