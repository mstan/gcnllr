/* SPDX-License-Identifier: MIT */
#include "compat.h"
#include <stdio.h>
#include <stdlib.h>
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static unsigned stores,commands;
u32 gcn_ipl_gx_su_cost(CPUState*,u32);
static u32 data=0x80200000u;
static bool writing(void* u,CPUState* c,u32 a,u32 n) {
    (void)u;
    if(a!=data+0x4ec || n!=4 || c->cycle_observation_suffix)abort();
    ++stores;return true;
}
static bool fifo(void* u,CPUState* c,const u8* p,u32 n) {
    (void)u;
    if(n!=3 || p[0]!=0x80 || p[1] || p[2]!=4 || c->gpr[1]!=0x80300000u ||
       read_be32(c->ram+(data&0x1fffffffu)+0x4ec))abort();
    ++commands;return true;
}
static void bus(CPUState* c,u32 a,u64 v,u8 n) {(void)c;(void)a;(void)v;(void)n;abort();}
static bool planned_store(void* u,CPUState* c,u32 a,u32 n) {
    (void)u;(void)c;return n==4 && a>=data+0xb4 && a<data+0xf4;
}
static bool planned_fifo(void* u,CPUState* c,const u8* p,u32 n) {
    (void)u;(void)c;return n==10 && p[0]==0x61 && p[5]==0x61;
}
static CPUState context(CPUState owner,u32 pc,u32 budget) {
    owner.pc=pc;owner.lr=0x80001000;owner.gpr[1]=0x80300000;owner.gpr[13]=0x80100000;
    owner.gpr[3]=0x80;owner.gpr[4]=0;owner.gpr[5]=4;owner.external_write=bus;
    owner.cycle_budget=owner.cycle_deadline_budget=budget;owner.downcount=0;
    write_be32(owner.ram+0x100000-32408,data);
    write_be32(owner.ram+0x200000+0x4d8,255);return owner;
}
int main(int argc,char** argv) {
    CHECK(argc==2);CPUState owner;CHECK(cpu_init(&owner));
    FILE* file=fopen(argv[1],"rb");CHECK(file);u8* image=malloc(0x200000);CHECK(image);
    CHECK(fread(image,1,0x200000,file)==0x200000);fclose(file);
    memcpy(owner.ram+0x1300000,image+0x820,0x16ffe0);free(image);
    GcnFirmwareServices config={NULL,writing,fifo};gcn_firmware_services_bind(&config);
    CPUState c=context(owner,0x8134CCF8u,34);
    CHECK(gcn_firmware_services_call(&c,c.pc) && c.pc==c.lr && c.downcount==-34);
    CHECK(stores==0 && commands==0 && !c.exception);
    c=context(owner,0x8134B1B8u,25);write_be32(c.ram+0x2004ec,0);
    CHECK(gcn_firmware_services_call(&c,c.pc) && c.pc==c.lr && c.downcount==-25);
    CHECK(stores==0 && commands==1 && !c.exception);
    c=context(owner,0x8134B1B8u,24);CPUState before=c;
    CHECK(!gcn_firmware_services_call(&c,c.pc) && !memcmp(&c,&before,sizeof(c)) && commands==1);
    c=context(owner,0x8134B1B8u,80);write_be32(c.ram+0x2004ec,1);before=c;
    CHECK(!gcn_firmware_services_call(&c,c.pc) && !memcmp(&c,&before,sizeof(c)));
    CHECK(read_be32(c.ram+0x2004ec)==1 && stores==0 && commands==1);
    c=context(owner,0x8134B1B8u,81);
    CHECK(gcn_firmware_services_call(&c,c.pc) && c.pc==c.lr && c.downcount==-81);
    CHECK(read_be32(c.ram+0x2004ec)==0 && stores==1 && commands==2 && !c.exception);
    // Unsupported dirty groups and modified code still run original bodies.
    c=context(owner,0x8134B1B8u,4096);write_be32(c.ram+0x2004ec,2);before=c;
    CHECK(!gcn_firmware_services_call(&c,c.pc) && !memcmp(&c,&before,sizeof(c)));
    write_be32(c.ram+0x2004ec,0);c.ram[0x134b1b8]^=1;before=c;
    CHECK(!gcn_firmware_services_call(&c,c.pc) && !memcmp(&c,&before,sizeof(c)));
    CHECK(stores==1 && commands==2 && !gcn_firmware_services_failed());
    // Compare the read-only planner to the actual maintained native service
    // across all TEV/indirect counts and varied enabled/disabled coordinates.
    // The planner must not mutate CPU or guest memory while selecting a cost.
    config=(GcnFirmwareServices){NULL,planned_store,planned_fifo};gcn_firmware_services_bind(&config);
    const u32 masks[]={0,1,0x55,255};
    for(unsigned m=0;m<4;m++)for(u32 ind=0;ind<=4;ind++)for(u32 tev=1;tev<=16;tev++) {
        memset(owner.ram+0x200000,0,0x500);c=context(owner,0x8134CCF8u,4096);
        write_be32(c.ram+0x2004d8,masks[m]);
        write_be32(c.ram+0x200200,(ind<<16)|((tev-1)<<10));
        write_be32(c.ram+0x20011c,0x123456);
        for(u32 n=0;n<16;n++)write_be32(c.ram+0x200498+n*4,n%3==0?255:n%8);
        u8 saved[0x500];memcpy(saved,c.ram+0x200000,sizeof(saved));before=c;
        const u32 cost=gcn_ipl_gx_su_cost(&c,c.gpr[1]);
        CHECK(cost && !memcmp(&c,&before,sizeof(c)) && !memcmp(saved,c.ram+0x200000,sizeof(saved)));
        CHECK(gcn_firmware_services_call(&c,c.pc) && c.downcount==-(s64)cost && !c.exception);
        CHECK(!gcn_firmware_services_failed());
    }
    cpu_free(&owner);return 0;
}
