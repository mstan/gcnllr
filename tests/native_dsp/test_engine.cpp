// SPDX-License-Identifier: MIT
#include "gcnllr/native_dsp.h"
#include "Common/CommonTypes.h"
#include "Core/DSP/DSPHost.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <cassert>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>
#include <stdexcept>
#include <algorithm>
struct Fixture {
    std::vector<uint8_t> ram=std::vector<uint8_t>(24*1024*1024);
    std::vector<uint8_t> aram=std::vector<uint8_t>(16*1024*1024);
    uint64_t time{};unsigned reads{},writes{},irqs{};bool reject{},pending{};
};
static bool prepare(void* user,uint32_t address,uint32_t size,bool writing) {
    auto& f=*static_cast<Fixture*>(user);assert(address+uint64_t(size)<=f.ram.size());
    if(f.reject)return false;
    if(f.pending) {std::fill_n(f.ram.data()+address,size,0x22);f.pending=false;}
    if(!writing)++f.reads;
    return true;
}
static bool written(void* user,uint32_t address,uint32_t size) {
    auto& f=*static_cast<Fixture*>(user);assert(address+uint64_t(size)<=f.ram.size());
    assert(f.ram[address]==0x22);++f.writes;return true;
}
static uint64_t ticks(void* user) {return static_cast<Fixture*>(user)->time;}
static void interrupt(void* user) {++static_cast<Fixture*>(user)->irqs;}
static std::vector<uint8_t> read(const char* path,size_t size) {
    std::ifstream stream(path,std::ios::binary);assert(stream);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(stream)),{});assert(bytes.size()==size);return bytes;
}
int main(int argc,char** argv) {
    assert(argc==3);auto rom=read(argv[1],8192),coef=read(argv[2],4096);Fixture f;
    GcnDspEngineConfig c{f.ram.data(),uint32_t(f.ram.size()),f.aram.data(),uint32_t(f.aram.size()),
        rom.data(),uint32_t(rom.size()),coef.data(),uint32_t(coef.size()),&f,prepare,written,ticks,interrupt};
    auto invalid=c;--invalid.irom_size;assert(!gcn_dsp_engine_create(&invalid));
    auto* engine=gcn_dsp_engine_create(&c);assert(engine && !gcn_dsp_engine_create(&c));
    uint16_t control{};assert(gcn_dsp_engine_read_control(engine,&control) && (control&4));
    assert(gcn_dsp_engine_write_control(engine,0x800));
    assert(gcn_dsp_engine_run(engine,10000));
    auto stats=gcn_dsp_engine_stats(engine);
    assert(stats.provider==2 && stats.native_instructions>0 && !stats.interpreter_instructions && !stats.misses && !stats.failed);
    printf("real IROM native=%llu bindings=%llu pc=%04x interpreter=0 misses=0\n",
        (unsigned long long)stats.native_instructions,(unsigned long long)stats.bindings,stats.pc);
    // The C boundary accepts DSP cycles, exactly once; the machine keeps the
    // PPC/6 remainder. No JIT or interpreter coverage mode exists in this build.
    const auto before=stats.native_instructions;
    assert(gcn_dsp_engine_write_control(engine,0x804));
    assert(gcn_dsp_engine_run(engine,50000));assert(gcn_dsp_engine_stats(engine).native_instructions==before);
    // Both DMA directions use the owner observer, with before-write effects.
    f.pending=true;uint16_t words[2]{};DSP::Host::DMAToDSP(words,0x80002000,4);
    assert(words[0]==0x2222 && words[1]==0x2222 && f.reads==1 && !f.pending);
    const uint16_t output[2]={0x1234,0xabcd};DSP::Host::DMAFromDSP(output,0xc0002000,4);
    assert(f.writes==1 && f.ram[0x2000]==0x12 && f.ram[0x2003]==0xcd);
    DSP::Host::WriteHostMemory(0x67,0x1000002);assert(DSP::Host::ReadHostMemory(2)==0x67);
    DSP::Host::InterruptRequest();assert(f.irqs>0);
    // Dropping INIT uploads IRAM but the held core does not execute it. Time
    // advances only through the supplied machine clock, never CSR read count.
    assert(gcn_dsp_engine_write_control(engine,4));
    for(int i=0;i<100;i++)assert(gcn_dsp_engine_read_control(engine,&control) && (control&0x400));
    f.time=129;assert(gcn_dsp_engine_read_control(engine,&control) && (control&0x400));
    f.time=130;assert(gcn_dsp_engine_read_control(engine,&control) && !(control&0x400));
    // Rejecting a real INIT upload propagates failure rather than exiting the
    // process or exposing partial stale memory as a successful device effect.
    assert(gcn_dsp_engine_write_control(engine,0x804));f.reject=true;
    assert(!gcn_dsp_engine_write_control(engine,4));assert(gcn_dsp_engine_stats(engine).failed);
    assert(!gcn_dsp_engine_run(engine,1));gcn_dsp_engine_destroy(engine);
    f.reject=false;engine=gcn_dsp_engine_create(&c);assert(engine);
    assert(!gcn_dsp_engine_stats(engine).native_instructions);
    std::fill_n(f.ram.data()+0x1000000,0x1000,0x5a);
    assert(gcn_dsp_engine_write_control(engine,4));
    assert(gcn_dsp_engine_write_control(engine,0));
    assert(!gcn_dsp_engine_run(engine,1));
    stats=gcn_dsp_engine_stats(engine);
    assert(stats.failed && stats.misses==1 && !stats.interpreter_instructions && !stats.native_instructions);
    gcn_dsp_engine_destroy(engine);
    puts("DSP native engine: ROM execution, singleton/lifecycle, halt, DMA observation/order, ARAM, clock and terminal rejection passed");
}
