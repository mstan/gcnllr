// SPDX-License-Identifier: MIT
#include "Common/CommonTypes.h"
#include "Common/Logging/Log.h"
#include "Common/Assert.h"
#include "engine_internal.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <stdexcept>
#include <vector>

struct Fixture {
    std::vector<uint8_t> ram=std::vector<uint8_t>(24*1024*1024,0x66);
    std::vector<uint8_t> aram=std::vector<uint8_t>(16*1024*1024);
    unsigned reads{},writes{};
};
static bool prepare(void* user,uint32_t at,uint32_t n,bool writing) {
    auto& f=*static_cast<Fixture*>(user);
    assert(at<=f.ram.size() && n<=f.ram.size()-at);
    if(!writing)++f.reads;
    return true;
}
static bool written(void* user,uint32_t at,uint32_t n) {
    auto& f=*static_cast<Fixture*>(user);
    assert(at<=f.ram.size() && n<=f.ram.size()-at);
    assert(std::all_of(f.ram.begin()+at,f.ram.begin()+at+n,[](uint8_t v){return v==0x66;}));
    ++f.writes;return true;
}
static uint64_t ticks(void*) {return 0;}
static void irq(void*) {}
static std::vector<uint8_t> read(const char* path,size_t n) {
    std::ifstream stream(path,std::ios::binary);assert(stream);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(stream)),{});
    assert(bytes.size()==n);return bytes;
}
static void transfer(DSP::SDSP& s,uint16_t control,uint16_t local,uint32_t main,uint16_t bytes) {
    s.WriteIFX(DSP::DSP_DSCR,control);
    s.WriteIFX(DSP::DSP_DSPA,local);
    s.WriteIFX(DSP::DSP_DSMAH,uint16_t(main>>16));
    s.WriteIFX(DSP::DSP_DSMAL,uint16_t(main));
    s.WriteIFX(DSP::DSP_DSBL,bytes);
}
int main(int argc,char** argv) {
    assert(argc==3);auto rom=read(argv[1],8192),coef=read(argv[2],4096);Fixture f;
    GcnDspEngineConfig c{f.ram.data(),uint32_t(f.ram.size()),f.aram.data(),uint32_t(f.aram.size()),
        rom.data(),uint32_t(rom.size()),coef.data(),uint32_t(coef.size()),&f,prepare,written,ticks,irq};
    auto* e=gcn_dsp_engine_create(&c);assert(e);auto& s=e->core->DSPState();
    // Test the actual IFX DMA trigger while the core is halted. The previously
    // unimplemented IRAM-out path must publish BE bytes through the host's
    // pre-write callback, just like DRAM-out, including the final local word.
    s.iram[0xffe]=0x1234;s.iram[0xfff]=0xabcd;
    transfer(s,DSP::DSP_CR_IMEM|DSP::DSP_CR_TO_CPU,0xffe,0x80002000,4);
    if(f.writes!=1 || f.ram[0x2000]!=0x12 || f.ram[0x2003]!=0xcd) {
        std::puts("IRAM-out did not deliver the actual source bytes");gcn_dsp_engine_destroy(e);return 1;
    }
    s.dram[0xffe]=0x5678;s.dram[0xfff]=0x9abc;
    transfer(s,DSP::DSP_CR_DMEM|DSP::DSP_CR_TO_CPU,0xffe,0xc0003000,4);
    assert(f.writes==2 && f.ram[0x3000]==0x56 && f.ram[0x3003]==0xbc);
    f.ram[0x4000]=0xde;f.ram[0x4001]=0xad;
    transfer(s,DSP::DSP_CR_DMEM|DSP::DSP_CR_FROM_CPU,0xfff,0x4000,2);
    assert(f.reads==1 && s.dram[0xfff]==0xdead);
    // Reject before any host access. Includes narrowing-wrap, crossing span,
    // old exit(0) length, and non-word length in every DMA direction.
    unsigned rejected=0;
    for(uint16_t control=0;control<4;control++) {
        for(auto bad:std::vector<std::pair<uint16_t,uint16_t>>{{0xfff,4},{0x8000,2},{0,0x4002},{0,3}}) {
            const auto reads=f.reads,writes=f.writes;
            bool threw=false;
            try {transfer(s,control,bad.first,0x5000,bad.second);}
            catch(const std::runtime_error&) {threw=true;}
            assert(threw && f.reads==reads && f.writes==writes);++rejected;
        }
    }
    const auto stats=gcn_dsp_engine_stats(e);
    assert(!stats.native_instructions && !stats.interpreter_instructions && !stats.misses);
    gcn_dsp_engine_destroy(e);
    std::printf("Actual IFX IRAM/DRAM bytes and before-write effects passed; %u invalid spans rejected without host access/process exit\n",rejected);
}
