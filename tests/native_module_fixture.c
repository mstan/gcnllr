/* SPDX-License-Identifier: MIT
 * Synthetic ABI/storage fixture. Contains no guest code or firmware. */
#include "StaticRecompABI.h"
#ifdef _WIN32
#define EXPORT __declspec(dllexport)
#else
#define EXPORT __attribute__((visibility("default")))
#endif
static CPUState cpu;
_Alignas(4096) static u8 memory[0x02000000];
static u32 mode,cpu_gets,ram_gets;
static bool (*edge)(void*,CPUState*,u32);
static void* edge_user;
static bool direct;
static const bool *failed,*decrementer;
static const u32 *cause,*mask;
static bool (*skip)(void*,const CPUState*,u32);
static void* skip_user;
static void (*word_writer)(u64,u8);
static void (*byte_writer)(const u8*,u32);
static bool (*sdk_ready)(void*,const CPUState*,u32);
static void* sdk_user;
static bool (*title_ready)(void*,const CPUState*,u32);
static void* title_user;
typedef struct {u32 simple,single[2],range_first[2],range_span[2];} SkipFast;
static const volatile SkipFast* inline_skip;
static int dispatch(CPUState* c,u32 pc) {
    if(pc!=0x80003100)return 0;
    c->gpr[0]++;c->pc+=4;
    if(edge)edge(edge_user,c,c->pc);
    return 1;
}
static void state_loaded(CPUState* c) {c->gpr[31]++;}
static const StaticRecompRange ranges[]={{0x80003100,0x80003108},{0x80004000,0x80004008}};
static const u64 hashes[]={0x86215C73DA2A3445ull,0x86215C73DA2A3445ull};
static StaticRecompModuleDesc descriptor={.abi_version=5,.cpu_abi_version=GXRUNTIME_CPU_ABI_VERSION,
    .cpu_state_size=sizeof(CPUState),.game_id="TEST01",.dispatch=dispatch,.on_state_loaded=state_loaded,
    .chunk_ranges=ranges,.num_chunk_ranges=1,.chunk_hashes=hashes};
EXPORT const StaticRecompModuleDesc* staticrecomp_get_module(void) {return &descriptor;}
EXPORT CPUState* bluewake_composite_guest_cpu(void) {cpu_gets++;return mode==3 ? NULL:&cpu;}
EXPORT u8* bluewake_composite_guest_mem1(u32* size) {*size=mode==4 ? sizeof(memory)-1:sizeof(memory);ram_gets++;return memory;}
EXPORT void fixture_configure(u32 value) {
    mode=value;cpu_gets=ram_gets=0;
    descriptor.abi_version=mode==1 ? 3:5;
    descriptor.cpu_state_size=mode==2 ? sizeof(CPUState)-1:sizeof(CPUState);
    descriptor.num_chunk_ranges=mode==5?2:1;
}
EXPORT u32 fixture_getters(void) {return cpu_gets+ram_gets;}
EXPORT void bluewake_set_edge_service(bool (*fn)(void*,CPUState*,u32),void* user) {edge=fn;edge_user=user;}
EXPORT int bluewake_composite_direct_calls_v2(bool enabled,const bool* f,const bool* d,const u32* c,const u32* m,
    bool (*fn)(void*,const CPUState*,u32),void* user) {
    direct=enabled && f && d && c && m && fn;
    failed=f;decrementer=d;cause=c;mask=m;skip=fn;skip_user=user;return direct;
}
EXPORT void bluewake_composite_set_gather_pipe(void (*fn)(u64,u8)) {word_writer=fn;}
EXPORT void bluewake_composite_set_gather_pipe_bytes(void (*fn)(const u8*,u32)) {byte_writer=fn;}
EXPORT u32 fixture_fast_status(void) {return (direct?1u:0u)|(word_writer?2u:0u)|(byte_writer?4u:0u);}
EXPORT bool fixture_fast_skip(u32 address) {
    if(!direct || *failed || cpu.exception || ((cpu.msr&PPC_MSR_EE) && (*decrementer || (*cause & *mask))))return false;
    if(inline_skip && inline_skip->simple)return address!=inline_skip->single[0] && address!=inline_skip->single[1] &&
        address-inline_skip->range_first[0]>inline_skip->range_span[0] &&
        address-inline_skip->range_first[1]>inline_skip->range_span[1];
    return skip(skip_user,&cpu,address);
}
EXPORT int bluewake_composite_direct_calls_v3(bool enabled,const bool* f,const bool* d,const u32* c,const u32* m,
    bool (*fn)(void*,const CPUState*,u32),void* user,const SkipFast* fast,bool verify) {
    (void)verify;inline_skip=enabled?fast:NULL;
    return bluewake_composite_direct_calls_v2(enabled,f,d,c,m,fn,user);
}
EXPORT bool fixture_inline_status(void) {return inline_skip && inline_skip->simple;}
EXPORT void fixture_fast_gather(void) {
    const u8 bytes[]={3,4,5};if(word_writer)word_writer(0x0102u,2);if(byte_writer)byte_writer(bytes,3);
}
EXPORT int bluewake_composite_native_math_v1(bool enabled,
    bool (*ready)(void*,const CPUState*,u32),void* user) {
    sdk_ready=enabled?ready:NULL;sdk_user=user;return sdk_ready!=NULL;
}
EXPORT bool fixture_sdk_apply(void) {
    if(!sdk_ready || !sdk_ready(sdk_user,&cpu,0x80003100))return false;
    cpu.gpr[10]+=17;cpu.pc=cpu.lr;return true;
}
EXPORT int bluewake_composite_native_game_math_v1(bool enabled,
    bool (*ready)(void*,const CPUState*,u32),void* user) {
    title_ready=enabled?ready:NULL;title_user=user;return title_ready!=NULL;
}
EXPORT bool fixture_title_probe(bool foreign_memory) {
    CPUState view=cpu;view.pc=0x80003100;view.gpr[1]-=512;
    if(foreign_memory)view.ram=NULL;
    return title_ready && title_ready(title_user,&view,view.pc);
}
