// SPDX-License-Identifier: MIT
#include "gcnllr/recompcore_fallback.h"
#include "gcnllr/recompcore_graphics.h"
#include "gcnllr/memory_access.h"
#include "gxruntime/guest_memory_dirty.h"
#include "../third_party/lle/runtime/native/gx/retail_texture_identity.hpp"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#define CHECK(x) do { if(!(x)){std::fprintf(stderr,"line %d: %s\n",__LINE__,#x);std::abort();} } while(0)

static CPUState cpu{};
static GcnNativeGraphics gx{};
static GcnNativeFallback fallback{};
static u8 memory[8u<<20], pages[GCN_NATIVE_MEMORY_PAGE_COUNT];
static u32 row=0x439920, first_size, copies, releases;
static bool deny;
static bool prepare(void*,u32 offset,u32 size,bool writing) {
    if(!first_size)first_size=size;
    return !deny && gcn_native_graphics_prepare_memory(&gx,offset,size,writing);
}
static void interpret(u32 raw) {
    cpu.pc=0x80003100;
    CHECK(gcn_native_fallback_instruction(&cpu,&fallback,raw,cpu.pc));
    CHECK(!cpu.exception);
}
int main() {
    CHECK(std::getenv("GCNLLR_VERIFY_GPU_RESOURCES"));
    cpu.ram=memory;cpu.ram_size=sizeof memory;cpu.msr=PPC_MSR_FP;
    gx.cpu=&cpu;
    CHECK(gcn_native_graphics_residency(&gx,pages,sizeof pages));
    gcn_native_memory_bind(pages,prepare,nullptr);
    dol_guest_memory_dirty_reset();
    u32 offset=0x10000;
    for(bool array:{false,true}) {
        // stb, sth, stw, stfd, dcbz, stmw r30..r31 via the actual decoder.
        for(u32 raw:{0x98830000u,0xb0830000u,0x90830000u,0xd8830000u,0x7c001fecu,0xbfc30000u}) {
            offset+=4096;
            std::memset(memory+offset,0x55,32);
            cpu.gpr[3]=(array?0xc0000000u:0x80000000u)+offset;
            cpu.gpr[4]=cpu.gpr[30]=0x12345678;cpu.gpr[31]=0xabcdef01;cpu.fpr[4]=1.25;
            gcnllr::RetailTextureIdentity ids;
            auto epoch=[&](uint64_t* value){return gcn_native_graphics_resource_epoch(&gx,offset,32,value);};
            auto query=[&](u64 scope){
                if(array)return ids.array_prefix(offset,memory+offset,32,scope);
                return ids.identify({offset,32,4,4,1,1},memory+offset,epoch,scope);
            };
            uint64_t before,after;
            CHECK(epoch(&before));
            // Extend the arm within its page. Writes outside both ranges
            // must leave it valid. The original range must still trap.
            uint64_t neighbor;
            CHECK(gcn_native_graphics_resource_epoch(&gx,offset+64,32,&neighbor));
            cpu.gpr[3]+=96;
            interpret(0x90830000u);
            cpu.gpr[3]-=96;
            CHECK((pages[offset>>12]&4) && epoch(&after) && before==after);
            const auto old=query(1);
            CHECK(query(1)==old);
            first_size=0;
            interpret(raw);
            CHECK(first_size && !(pages[offset>>12]&4));
            if(raw==0x7c001fecu)CHECK(first_size==32 && !memory[offset+31]);
            if(raw==0xbfc30000u)CHECK(memory[offset+7]==1);
            CHECK(epoch(&after) && before!=after);
            const auto updated=query(2);
            CHECK(updated.first==old.first && updated.second!=old.second && ids.comparisons==1);
            CHECK(query(2)==updated);
            if(!array)CHECK(ids.verified==2);
        }
    }
    GcnllrNativeGxApi api{};
    api.materialize_copy=[](uint64_t){++copies;std::memset(memory+row,0x77,32);return 1;};
    api.release_copy=[](uint64_t){++releases;};
    gx.renderer=&api;
    const GcnResidentRows rows{row,32,1,32};
    uint64_t generation;
    CHECK(gcn_resident_memory_publish(gx.resident,1,&rows,&generation));
    cpu.gpr[3]=0x80439920;
    interpret(0x80830000); // lwz
    CHECK(cpu.gpr[4]==0x77777777 && copies==1);
    CHECK(gcn_resident_memory_publish(gx.resident,2,&rows,&generation));
    cpu.gpr[4]=0x11223344;
    interpret(0x90830000);
    CHECK(copies==2 && releases==2 && memory[row]==0x11 && memory[row+4]==0x77);
    CHECK(!gcn_resident_memory_pending(gx.resident,row,4));
    CHECK(gcn_resident_memory_publish(gx.resident,3,&rows,&generation));
    deny=true;
    interpret(0x7c001fec);
    CHECK(memory[row]==0x11 && memory[row+31]==0x77);
    deny=false;
    CHECK(gcn_resident_memory_destroy(gx.resident));
    gcn_native_memory_bind(nullptr,nullptr,nullptr);
    std::puts("Interpreter ownership: 12 resource stores, display load/store and failed line passed");
}
