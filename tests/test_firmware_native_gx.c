/* SPDX-License-Identifier: MIT
 * Replay captured caller inputs against the original static/AOT BIOS CPU.
 * This is an observable CPU/RAM/FIFO oracle, not an opcode interpreter. */
#include "gcnllr/firmware_services.h"
#include "gcnllr/firmware_module.h"
#include "gcnllr/memory_access.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#define REQUIRE(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
#define RAM_BYTES 0x1800000u
static u8 pipe_bytes[65536];
static u32 pipe_size,return_address;
static bool io_failed;
/* The semantic operation is also compared directly, independently of the
 * selected wrapper's admission/cooldown policy. It never decodes guest code. */
extern bool gcn_ipl_texture_sampler(CPUState*);
static void fifo_bytes(const u8* p,u32 n){
    if(n>sizeof(pipe_bytes)-pipe_size){io_failed=true;return;}
    memcpy(pipe_bytes+pipe_size,p,n);pipe_size+=n;
}
static void fifo_word(u64 value,u8 size){u8 bytes[8];
    if(size>8){io_failed=true;return;}
    for(unsigned i=0;i<size;i++)bytes[i]=(u8)(value>>(8u*(size-i-1u)));
    fifo_bytes(bytes,size);
}
static u64 bus_read(CPUState* cpu,u32 address,u8 size){
    (void)cpu;fprintf(stderr,"unexpected read %08X/%u\n",address,size);io_failed=true;return 0;
}
static void bus_write(CPUState* cpu,u32 address,u64 value,u8 size){
    (void)cpu;
    if((address&~31u)!=0xCC008000u){io_failed=true;return;}
    fifo_word(value,size);
}
static bool stop_at_return(void* user,CPUState* cpu,u32 address){
    (void)user;(void)cpu;return address==return_address;
}
static bool written(void* user,CPUState* cpu,u32 address,u32 size){
    (void)user;
    const u32 p=address&0x1fffffffu;return p<=cpu->ram_size && size<=cpu->ram_size-p;
}
static bool fifo(void* user,CPUState* cpu,const u8* p,u32 n){
    (void)user;(void)cpu;fifo_bytes(p,n);return !io_failed;
}
static bool same_arch(const CPUState* a,const CPUState* b){
    return !memcmp(a->gpr,b->gpr,sizeof(a->gpr)) && !memcmp(a->fpr,b->fpr,sizeof(a->fpr)) &&
        !memcmp(a->ps1,b->ps1,sizeof(a->ps1)) && a->cr==b->cr && a->xer==b->xer &&
        a->ctr==b->ctr && a->lr==b->lr && a->pc==b->pc && a->msr==b->msr &&
        !memcmp(a->gqr,b->gqr,sizeof(a->gqr)) && a->hid2==b->hid2 &&
        a->fpscr==b->fpscr && a->reserve_valid==b->reserve_valid && a->reserve_addr==b->reserve_addr;
}
static CPUState architectural(const CPUState* from,u8* ram){
    CPUState s={0};
    memcpy(s.gpr,from->gpr,sizeof(s.gpr));memcpy(s.fpr,from->fpr,sizeof(s.fpr));
    memcpy(s.ps1,from->ps1,sizeof(s.ps1));memcpy(s.gqr,from->gqr,sizeof(s.gqr));
    s.pc=from->pc;s.lr=from->lr;s.ctr=from->ctr;s.cr=from->cr;s.xer=from->xer;
    s.msr=from->msr;s.hid2=from->hid2;s.fpscr=from->fpscr;
    s.reserve_valid=from->reserve_valid;s.reserve_addr=from->reserve_addr;
    s.ram=ram;s.ram_size=RAM_BYTES;s.cycle_budget=s.cycle_deadline_budget=65536;
    s.external_read=bus_read;s.external_write=bus_write;return s;
}
static bool read_exact(const char* path,void* p,size_t n){
    FILE* f=fopen(path,"rb");if(!f)return false;
    bool ok=fread(p,1,n,f)==n && fgetc(f)==EOF;fclose(f);return ok;
}
int main(int argc,char** argv){
    REQUIRE(argc==3);
    HMODULE lib=LoadLibraryA(argv[1]);REQUIRE(lib);
    GcnGetFirmwareModuleApi get=(GcnGetFirmwareModuleApi)GetProcAddress(lib,"gcnllr_firmware_module_v2");
    CPUState* (*get_cpu)(void)=(void*)GetProcAddress(lib,"bluewake_composite_guest_cpu");
    u8* (*get_mem)(u32*)=(void*)GetProcAddress(lib,"bluewake_composite_guest_mem1");
    void (*set_word)(void(*)(u64,u8))=(void*)GetProcAddress(lib,"bluewake_composite_set_gather_pipe");
    void (*set_bytes)(void(*)(const u8*,u32))=(void*)GetProcAddress(lib,"bluewake_composite_set_gather_pipe_bytes");
    REQUIRE(get && get_cpu && get_mem && set_word && set_bytes);
    const GcnFirmwareModuleApi* api=get();REQUIRE(api && api->abi==GCN_FIRMWARE_MODULE_ABI && api->cpu_size==sizeof(CPUState));
    u32 capacity=0;u8* ram=get_mem(&capacity);CPUState* cpu=get_cpu();REQUIRE(ram && cpu && capacity==RAM_BYTES);
    u8* before=malloc(RAM_BYTES);u8* expected=malloc(RAM_BYTES);REQUIRE(before && expected);
    static u8 clear_pages[GCN_NATIVE_MEMORY_PAGE_COUNT];gcn_native_memory_bind(clear_pages,NULL,NULL);
    GcnFirmwareServices services={NULL,written,fifo};gcn_firmware_services_bind(&services);
    api->bind_context(NULL,stop_at_return,NULL);set_word(fifo_word);set_bytes(fifo_bytes);
    char pattern[2048],path[2048];snprintf(pattern,sizeof(pattern),"%s/*.cpu",argv[2]);
    WIN32_FIND_DATAA data;HANDLE find=FindFirstFileA(pattern,&data);REQUIRE(find!=INVALID_HANDLE_VALUE);
    unsigned captures=0,accepted=0,declined=0;
    do{
        u32 address=0;if(sscanf(data.cFileName,"%8x.cpu",&address)!=1)continue;
        CPUState capture;snprintf(path,sizeof(path),"%s/%08X.cpu",argv[2],address);REQUIRE(read_exact(path,&capture,sizeof(capture)));
        snprintf(path,sizeof(path),"%s/%08X.mem1",argv[2],address);REQUIRE(read_exact(path,before,RAM_BYTES));
        const unsigned variants=address==0x8134C5ECu?55:1;
        for(unsigned variant=0;variant<variants;++variant) {
        CPUState initial=architectural(&capture,ram);REQUIRE(initial.pc==address);
        if(variant) {
            static const float values[]={-8.f,-4.f,-3.75f,-0.0f,0.f,0.1f,3.99f,4.f,8.f,10.f,12.f};
            initial.fpr[1]=values[(variant*3)%11];initial.fpr[2]=values[(variant*7+2)%11];
            initial.fpr[3]=values[(variant*5+1)%11];
            initial.gpr[4]=variant%6;initial.gpr[5]=(variant/6)%3;
            initial.gpr[6]=(variant/18)%2;initial.gpr[7]=(variant/9)%2;initial.gpr[8]=(variant/3)%3;
            const u32 object=initial.gpr[3]&0x1fffffffu;
            write_be32(before+object,variant*0x9e3779b1u);write_be32(before+object+4,variant*0x85ebca77u);
        }
        /* Intra-chunk AOT returns normally continue straight into the caller,
         * without an owner boundary. Give both implementations the same
         * out-of-coverage return sentinel so the oracle stops at this call. */
        initial.lr=0x812FFFFCu;
        memcpy(ram,before,RAM_BYTES);*cpu=initial;return_address=initial.lr&~3u;pipe_size=0;io_failed=false;
        REQUIRE(api->dispatch(cpu));
        if(cpu->exception || io_failed || cpu->pc!=return_address)
            fprintf(stderr,"reference %08X: pc=%08X return=%08X exception=%08X io=%u downcount=%lld\n",address,cpu->pc,return_address,cpu->exception,io_failed,(long long)cpu->downcount);
        REQUIRE(!cpu->exception && !io_failed && cpu->pc==return_address);
        CPUState reference=*cpu;memcpy(expected,ram,RAM_BYTES);u8 stream[65536];u32 bytes=pipe_size;memcpy(stream,pipe_bytes,bytes);
        memcpy(ram,before,RAM_BYTES);*cpu=initial;pipe_size=0;io_failed=false;
        const bool handled=variant?gcn_ipl_texture_sampler(cpu):gcn_firmware_native_gx_call(cpu,address);++captures;
        if(variant)REQUIRE(handled);
        if(handled){
            if(!same_arch(cpu,&reference)){
                for(unsigned i=0;i<32;i++)if(cpu->gpr[i]!=reference.gpr[i])fprintf(stderr,"%08X GPR%u %08X != %08X\n",address,i,cpu->gpr[i],reference.gpr[i]);
                fprintf(stderr,"%08X cr %08X/%08X fpscr %08X/%08X pc %08X/%08X\n",address,cpu->cr,reference.cr,cpu->fpscr,reference.fpscr,cpu->pc,reference.pc);
                REQUIRE(same_arch(cpu,&reference));
            }
            REQUIRE(cpu->downcount==reference.downcount);
            REQUIRE(!memcmp(ram,expected,RAM_BYTES));REQUIRE(bytes==pipe_size && !memcmp(stream,pipe_bytes,bytes));++accepted;
            printf("%08X accepted: architectural registers, full MEM1, FIFO and cycle charge match native floor\n",address);
        }else{
            REQUIRE(same_arch(cpu,&initial) && !memcmp(ram,before,RAM_BYTES) && !pipe_size);++declined;
            printf("%08X declined without register/RAM/FIFO effects; needs broader native footprint\n",address);
        }
        /* Short-deadline rejection must never leave speculative stores. */
        memcpy(ram,before,RAM_BYTES);*cpu=initial;cpu->cycle_deadline_budget=1;CPUState short_input=*cpu;
        pipe_size=0;REQUIRE(!(variant?gcn_ipl_texture_sampler(cpu):gcn_firmware_native_gx_call(cpu,address)));
        REQUIRE(same_arch(cpu,&short_input) && !memcmp(ram,before,RAM_BYTES) && !pipe_size);
        }
    }while(FindNextFileA(find,&data));
    FindClose(find);REQUIRE(captures && accepted && !gcn_firmware_services_failed());
    printf("native GX oracle: captures=%u accepted=%u conservative-declines=%u\n",captures,accepted,declined);
    api->bind_context(NULL,NULL,NULL);set_bytes(NULL);set_word(NULL);FreeLibrary(lib);free(expected);free(before);return 0;
}
#else
int main(void){puts("This fixture requires the Windows AOT module; runtime replay itself is portable C.");return 0;}
#endif
