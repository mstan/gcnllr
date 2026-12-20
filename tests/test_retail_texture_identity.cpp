// SPDX-License-Identifier: MIT
#include "../third_party/lle/runtime/native/gx/retail_texture_identity.hpp"
#include <cstdio>
int main(){
    gcnllr::RetailTextureIdentity cache;
    gcnllr::RetailTextureIdentity::Key key{256,4,2,2,0,1};
    std::array<uint8_t,4> bytes{1,2,3,4};uint64_t epoch=1;
    auto tracked=[&](uint64_t* p){*p=epoch;return true;};
    auto unknown=[](uint64_t*){return false;};
    const auto a=cache.identify(key,bytes.data(),tracked);
    if(cache.identify(key,bytes.data(),tracked)!=a)return 1;
    bytes[0]=9;++epoch;auto b=cache.identify(key,bytes.data(),tracked);
    if(b.first!=a.first || b.second==a.second)return 2;
    auto c=cache.identify(key,bytes.data(),unknown);
    if(c.first!=a.first || c.second==b.second || cache.identify(key,bytes.data(),unknown)!=c)return 3;
    bytes[2]=7;auto d=cache.identify(key,bytes.data(),unknown);if(d.second==c.second)return 4;
    ++key[4];if(cache.identify(key,bytes.data(),tracked).first==a.first)return 5;
    cache.clear();--key[4];if(cache.identify(key,bytes.data(),tracked).first==a.first)return 6;
    const auto prefix=cache.array_prefix(256,bytes.data(),2,1);
    if(cache.array_prefix(256,bytes.data(),4,1)!=prefix ||
       cache.array_prefix(256,bytes.data(),1,1)!=prefix || cache.scope_hits!=1)return 7;
    // A new FIFO call can first request a short, unchanged prefix, then
    // encounter a write in its tail when a later draw uses more vertices.
    bytes[3]^=1;
    if(cache.array_prefix(256,bytes.data(),2,2)!=prefix)return 8;
    const auto updated=cache.array_prefix(256,bytes.data(),4,2);
    if(updated.first!=prefix.first || updated.second==prefix.second)return 9;
    bytes[0]^=1;
    if(cache.array_prefix(256,bytes.data(),1,3)==updated)return 10;
    cache.clear();
    const auto tex=cache.identify(key,bytes.data(),tracked,0,3);
    const auto arr=cache.array_prefix(256,bytes.data(),4,4,3);
    for(uint32_t i=1;i<=512;++i) {
        auto other=key;other[0]+=i*32;
        cache.identify(other,bytes.data(),tracked,0,4);
        cache.array_prefix(other[0],bytes.data(),4,4,4);
    }
    auto q=cache.queries,r=cache.reused,calls=cache.comparisons,n=cache.compared_bytes;
    if(cache.identify(key,bytes.data(),tracked,0,3)!=tex ||
       cache.array_prefix(256,bytes.data(),4,4,3)!=arr ||
       cache.queries!=q+2 || cache.reused!=r+2 ||
       cache.comparisons!=calls || cache.compared_bytes!=n)return 11;
    cache.clear();
    if(cache.identify(key,bytes.data(),tracked,0,3).first==tex.first ||
       cache.array_prefix(256,bytes.data(),4,4,3).first==arr.first)return 12;
    puts("Retail texture and vertex array identity checks passed");
}
