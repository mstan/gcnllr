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
    puts("retail texture identity: tracked writes, unknown-writer exact comparison, format and owner lifetime pass");
}
