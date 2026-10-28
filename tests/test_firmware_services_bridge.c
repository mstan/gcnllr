/* SPDX-License-Identifier: MIT */
#include "compat.h"
#include <stdio.h>
#include <stdlib.h>
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static unsigned writes,observations;
static u32 observed_offset,observed_size;
static u8* ram;
static bool allow_write=true;
static bool writing(void* user,CPUState* c,u32 address,u32 size) {
    (void)user;
    if((address&0x1fffffffu)!=0x10100u || size!=48 || c->cycle_observation_suffix)abort();
    if(!allow_write)return false;
    ++writes;return true;
}
static bool fifo(void* user,CPUState* c,const u8* bytes,u32 size) {
    (void)user;(void)c;(void)bytes;(void)size;abort();return false;
}
static bool observe(void* user,u32 offset,u32 size,bool store) {
    u8* pages=user;++observations;observed_offset=offset;observed_size=size;
    if(store || offset!=0x10000u || size!=48)return false;
    memset(ram+offset,0,size);
    for(unsigned i=0;i<12;i++)write_be32(ram+offset+i*4,0x3f000000u+i*1024);
    pages[offset>>GCN_NATIVE_MEMORY_PAGE_SHIFT]=0;return true;
}
static CPUState context(CPUState c) {
    c.pc=0x81339F14u;c.lr=0x80001000u;c.msr=PPC_MSR_FP;
    c.hid2=PPC_HID2_PSE|PPC_HID2_LSQE;c.gqr[0]=0;c.fpscr=0;
    c.gpr[3]=0x80010000u;c.gpr[4]=0x80010100u;
    c.cycle_budget=c.cycle_deadline_budget=100;c.downcount=-3;
    return c;
}
int main(int argc,char** argv) {
    CHECK(argc==2);CPUState owner;CHECK(cpu_init(&owner));ram=owner.ram;
    FILE* file=fopen(argv[1],"rb");CHECK(file);
    u8* image=malloc(0x200000);CHECK(image);
    CHECK(fread(image,1,0x200000,file)==0x200000);fclose(file);
    memcpy(ram+0x1300000,image+0x820,0x16ffe0);free(image);
    GcnFirmwareServices service={NULL,writing,fifo};gcn_firmware_services_bind(&service);
    for(unsigned i=0;i<12;i++)write_be32(ram+0x10000+i*4,0x3f000000u+i*1024);
    memset(ram+0x10100,0xa5,48);
    CPUState c=context(owner);c.cycle_observation_suffix=17;
    CHECK(gcn_firmware_services_call(&c,c.pc));
    CHECK(c.pc==c.lr && c.downcount==-16 && !c.exception && writes==1);
    CHECK(!memcmp(ram+0x10000,ram+0x10100,48));
    CHECK(gcn_firmware_services_calls()==1);
    c=context(owner);c.cycle_deadline_budget=15;CPUState before=c;
    memset(ram+0x10100,0xa5,48);u8 output[48];memcpy(output,ram+0x10100,48);
    CHECK(!gcn_firmware_services_call(&c,c.pc));
    CHECK(!memcmp(&c,&before,sizeof(c)) && !memcmp(output,ram+0x10100,48) && writes==1);
    c=context(owner);ram[0x1339f14]^=1;before=c;
    CHECK(!gcn_firmware_services_call(&c,c.pc) && !memcmp(&c,&before,sizeof(c)));
    ram[0x1339f14]^=1;
    c=context(owner);g_ppc_guest_aliases_overlap_mem1=true;before=c;
    CHECK(!gcn_firmware_services_call(&c,c.pc) && !memcmp(&c,&before,sizeof(c)));
    g_ppc_guest_aliases_overlap_mem1=false;
    u8 pages[GCN_NATIVE_MEMORY_PAGE_COUNT]={0};pages[0x10000>>GCN_NATIVE_MEMORY_PAGE_SHIFT]=1;
    gcn_native_memory_bind(pages,observe,pages);memset(ram+0x10000,0xcc,48);
    c=context(owner);c.reserve_valid=true;c.reserve_addr=0x80010110u;
    CHECK(gcn_firmware_services_call(&c,c.pc));
    CHECK(observations==1 && observed_offset==0x10000 && observed_size==48);
    CHECK(!memcmp(ram+0x10000,ram+0x10100,48) && !c.reserve_valid && writes==2);
    gcn_native_memory_bind(NULL,NULL,NULL);
    allow_write=false;c=context(owner);memset(ram+0x10100,0xa5,48);memcpy(output,ram+0x10100,48);
    CHECK(gcn_firmware_services_call(&c,c.pc));
    CHECK(gcn_firmware_services_failed() && (c.exception&PPC_EXC_PROGRAM));
    CHECK(!memcmp(output,ram+0x10100,48) && writes==2 && gcn_firmware_services_calls()==2);
    CHECK(gcn_fifo_try_submit(&c,NULL,0)); /* No FIFO callback/fallback after failure. */
    cpu_free(&owner);
    return 0;
}
