/* SPDX-License-Identifier: MIT */
#include "gcnllr/native_module.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <dlfcn.h>
#endif
static bool boundary(void* user,CPUState* cpu,u32 address) {
    assert(address==0x80003104 && cpu->pc==address);(*(unsigned*)user)++;return true;
}
static bool fast_boundary(void* user,CPUState* cpu,u32 address) {(void)cpu;(void)address;return *(bool*)user;}
static u8 gathered[5];static unsigned gathered_size;
static void word(u64 v,u8 size) {assert(size==2);gathered[gathered_size++]=(u8)(v>>8);gathered[gathered_size++]=(u8)v;}
static void bytes(const u8* p,u32 n) {assert(gathered_size+n<=sizeof gathered);memcpy(gathered+gathered_size,p,n);gathered_size+=n;}
int main(int argc,char** argv) {
    assert(argc==2);
#ifdef _WIN32
    HMODULE library=LoadLibraryA(argv[1]);assert(library);
    void (*configure)(u32)=(void(*)(u32))GetProcAddress(library,"fixture_configure");
    u32 (*getters)(void)=(u32(*)(void))GetProcAddress(library,"fixture_getters");
    u32 (*fast_status)(void)=(u32(*)(void))GetProcAddress(library,"fixture_fast_status");
    bool (*fast_skip)(u32)=(bool(*)(u32))GetProcAddress(library,"fixture_fast_skip");
    void (*fast_gather)(void)=(void(*)(void))GetProcAddress(library,"fixture_fast_gather");
    bool (*sdk_apply)(void)=(bool(*)(void))GetProcAddress(library,"fixture_sdk_apply");
    bool (*inline_status)(void)=(bool(*)(void))GetProcAddress(library,"fixture_inline_status");
    bool (*title_probe)(bool)=(bool(*)(bool))GetProcAddress(library,"fixture_title_probe");
#else
    void* library=dlopen(argv[1],RTLD_NOW|RTLD_LOCAL);assert(library);
    void (*configure)(u32)=(void(*)(u32))dlsym(library,"fixture_configure");
    u32 (*getters)(void)=(u32(*)(void))dlsym(library,"fixture_getters");
    u32 (*fast_status)(void)=(u32(*)(void))dlsym(library,"fixture_fast_status");
    bool (*fast_skip)(u32)=(bool(*)(u32))dlsym(library,"fixture_fast_skip");
    void (*fast_gather)(void)=(void(*)(void))dlsym(library,"fixture_fast_gather");
    bool (*sdk_apply)(void)=(bool(*)(void))dlsym(library,"fixture_sdk_apply");
    bool (*inline_status)(void)=(bool(*)(void))dlsym(library,"fixture_inline_status");
    bool (*title_probe)(bool)=(bool(*)(bool))dlsym(library,"fixture_title_probe");
#endif
    assert(configure && getters);
    configure(0);assert(!gcn_native_module_open(argv[1],"OTHER1") && !getters());
    for(u32 mode=1;mode<=4;mode++) {
        configure(mode);assert(!gcn_native_module_open(argv[1],"TEST01"));
        if(mode<=2)assert(!getters()); /* ABI checked before calling storage getters. */
    }
    configure(0);
    GcnNativeModule* m=gcn_native_module_open(argv[1],"TEST01");assert(m);
    CPUState* cpu=gcn_native_module_cpu(m);assert(cpu && cpu->ram && cpu->ram_size==0x01800000);
    assert(cpu->pc==0 && cpu->gpr[31]==0);
    assert(cpu->ram[0x100]==0 && cpu->ram[0x3000]==0 && cpu->ram[0x1300000]==0);
    cpu->ram[0x100]=0x77;gcn_native_module_state_loaded(m);
    assert(cpu->ram[0x100]==0x77 && cpu->gpr[31]==1);
    cpu->pc=0x80003100;
    assert(!gcn_native_module_call(m) && !cpu->gpr[0]);
    write_be32(cpu->ram+0x3100,0x60000000);write_be32(cpu->ram+0x3104,0x60000000);
    gcn_native_module_invalidate(m,0x3100,8);
    unsigned boundaries=0;gcn_native_module_set_boundary(m,boundary,&boundaries);
    assert(gcn_native_module_call(m) && cpu->gpr[0]==1 && boundaries==1);
    assert(fast_status && fast_skip && fast_gather);
    bool failed=false,dec=false,blocked=false;u32 cause=0,mask=4;
    gcn_native_module_set_boundary(m,fast_boundary,&blocked);
    const GcnNativeModuleFastConfig fast={&failed,&dec,&cause,&mask,word,bytes};
    gcn_native_module_set_fast_paths(m,&fast);assert(fast_status()==7);
    cpu->msr|=PPC_MSR_EE;assert(fast_skip(0x80003100));
    failed=true;assert(!fast_skip(0x80003100));failed=false;
    dec=true;assert(!fast_skip(0x80003100));cpu->msr&=~PPC_MSR_EE;assert(fast_skip(0x80003100));
    dec=false;cpu->msr|=PPC_MSR_EE;cause=4;assert(!fast_skip(0x80003100));mask=0;assert(fast_skip(0x80003100));
    blocked=true;assert(!fast_skip(0x80003100));blocked=false;assert(!fast_skip(0x80008000));
    fast_gather();const u8 expected[]={1,2,3,4,5};assert(gathered_size==5 && !memcmp(gathered,expected,5));
    cpu->pc=0x80003100;cpu->ram[0x3101]^=1;
    gcn_native_module_invalidate(m,0xC0003100,8);
    assert(!gcn_native_module_call(m) && cpu->gpr[0]==1 && boundaries==1);
    assert(!fast_skip(0x80003100));
    gcn_native_module_set_fast_paths(m,NULL);assert(fast_status()==0);
    const GcnNativeModuleStats stats=gcn_native_module_stats(m);
    assert(stats.calls==1 && stats.rejections==2);
    gcn_native_module_close(m);
    /* Native SDK readiness validates callees spanning an unvisited chunk,
     * rejects pending observation/terminal conditions, and detaches on LLE. */
    configure(5);m=gcn_native_module_open(argv[1],"TEST01");assert(m && sdk_apply);
    cpu=gcn_native_module_cpu(m);cpu->pc=0x80003100;cpu->lr=0x80003104;
    write_be32(cpu->ram+0x3100,0x60000000);write_be32(cpu->ram+0x3104,0x60000000);
    bool sdk_blocked=false;
    gcn_native_module_set_boundary(m,fast_boundary,&sdk_blocked);
    GcnNativeModuleFastConfig sdk=fast;sdk.sdk_hle=true;
    gcn_native_module_set_fast_paths(m,&sdk);
    assert(gcn_native_module_stats(m).sdk_providers==1);
    assert(!sdk_apply() && !cpu->gpr[10]); /* distant code is not loaded */
    write_be32(cpu->ram+0x4000,0x60000000);write_be32(cpu->ram+0x4004,0x60000000);
    gcn_native_module_invalidate(m,0x4000,8);
    assert(sdk_apply() && cpu->gpr[10]==17 && cpu->pc==cpu->lr);
    assert(inline_status && !inline_status()); /* arbitrary observer stays active */
    failed=true;assert(!sdk_apply() && cpu->gpr[10]==17);failed=false;
    sdk_blocked=true;assert(!sdk_apply());sdk_blocked=false;
    cpu->exception=1;assert(!sdk_apply());cpu->exception=0;
    gcn_native_module_set_boundary(m,NULL,NULL);
    sdk.inline_boundary=true;gcn_native_module_set_fast_paths(m,&sdk);
    assert(inline_status() && fast_skip(0x80003100));
    assert(fast_skip(0x80003104) && !fast_skip(0x80003108) && !fast_skip(0x80004000));
    mask=4;cause=4;cpu->msr|=PPC_MSR_EE;assert(!fast_skip(0x80003100));cause=0;
    assert(title_probe && !title_probe(false));
    sdk.title_math=true;gcn_native_module_set_fast_paths(m,&sdk);
    assert(gcn_native_module_stats(m).sdk_providers==17);
    const u32 stack=cpu->gpr[1];
    assert(title_probe(false) && !title_probe(true) && cpu->gpr[1]==stack);
    failed=true;assert(!title_probe(false));failed=false;
    gcn_native_module_set_boundary(m,fast_boundary,&sdk_blocked);
    assert(!inline_status() && !title_probe(false)); /* a new observer revokes view approval */
    gcn_native_module_set_boundary(m,NULL,NULL);gcn_native_module_set_fast_paths(m,&sdk);
    cpu->ram[0x4001]^=1;gcn_native_module_invalidate(m,0x4000,8);
    assert(!inline_status()); /* approval revoked before the next native call */
    assert(!sdk_apply() && cpu->gpr[10]==17);
    sdk.sdk_hle=false;sdk.title_math=false;gcn_native_module_set_fast_paths(m,&sdk);
    assert(!sdk_apply() && !gcn_native_module_stats(m).sdk_providers);
    gcn_native_module_close(m);
#ifdef _WIN32
    FreeLibrary(library);
#else
    dlclose(library);
#endif
    puts("native module: ABI/storage, no boot payload, live code identity, boundary and invalidation passed");
    return 0;
}
