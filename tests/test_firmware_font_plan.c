/* SPDX-License-Identifier: MIT */
#include "compat.h"
#include <stdio.h>
#include <stdlib.h>
#define CHECK(x) do{if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static u8 pages[GCN_NATIVE_MEMORY_PAGE_COUNT];
static unsigned prepared,committed,unexpected_reads;
static bool writing(void* u,CPUState* c,u32 a,u32 n){(void)u;(void)c;(void)a;(void)n;return true;}
static bool fifo(void* u,CPUState* c,const u8* b,u32 n){(void)u;(void)c;(void)b;(void)n;abort();return false;}
static bool observe(void* u,u32 a,u32 n,bool store){
    (void)u;if(!store){++unexpected_reads;return false;}
    if(n)for(u32 p=a>>12;p<=(a+n-1)>>12;p++)pages[p]=0;return true;
}
static bool prepare_write(void* u,CPUState* c,u32 a,u32 n){
    (void)u;(void)c;++prepared;return gcn_native_memory_prepare_offset(a&0x1fffffffu,n,true);
}
static bool commit_write(void* u,CPUState* c,u32 a,u32 n){(void)u;(void)c;(void)a;(void)n;++committed;return true;}
static void put(u8* p,u32 v){write_be32(p,v);}
static void half_put(u8* p,u16 v){write_be16(p,v);}
static CPUState setup(u8* ram,unsigned variant){
    CPUState c={0};c.ram=ram;c.ram_size=0x1800000u;c.pc=0x81308B6C;c.lr=0x80001000;
    c.gpr[1]=0x80100000;c.gpr[13]=0x80110000;c.cr=0x12345678;c.xer=0xA0000000;
    c.gpr[3]=0x80020000;c.gpr[4]=0x80040000;c.gpr[5]=0x8005001e;c.gpr[6]=0x80050100;
    c.gpr[7]=c.gpr[8]=1;c.gpr[9]=0;c.cycle_budget=c.cycle_deadline_budget=100000;
    for(unsigned i=14;i<32;i++)c.gpr[i]=0x12340000+i;
    memset(ram+0x20000,0,28);half_put(ram+0x20008,variant&1?100:65535);
    half_put(ram+0x20016,variant%3);half_put(ram+0x20018,20);half_put(ram+0x2001a,14);
    memset(ram+0x145f200,0,34);half_put(ram+0x145f208,12);half_put(ram+0x145f20a,4);
    half_put(ram+0x145f210,16);half_put(ram+0x145f212,16);
    put(ram+0x108324,0x80030000);half_put(ram+0x1083ac,1);put(ram+0x100008,0);
    for(unsigned i=0;i<224;i++)ram[0x30000+i]=(u8)(1+(i+variant)%5);
    snprintf((char*)ram+0x40000,128,"ABCD%u\nEFG",variant);
    memset(ram+0x50000,0xa5,0x110);return c;
}
int main(int argc,char** argv){
    CHECK(argc==2);u8* ram=calloc(1,0x1800000u);u8* expected_ram=malloc(0x1800000u);u8* image=malloc(0x200000u);CHECK(ram&&expected_ram&&image);
    FILE* file=fopen(argv[1],"rb");CHECK(file&&fread(image,1,0x200000u,file)==0x200000u);fclose(file);
    memcpy(ram+0x1300000,image+0x820,0x16ffe0);free(image);
    GcnFirmwareServices config={0};config.writing=writing;config.fifo=fifo;config.prepare=prepare_write;config.commit=commit_write;
    gcn_native_memory_bind(pages,observe,NULL);gcn_firmware_services_bind(&config);
    for(unsigned v=0;v<8;v++){
        CPUState c=setup(ram,v);c.reserve_valid=true;c.reserve_addr=0x80050020;
        memcpy(expected_ram,ram,0x1800000u);CPUState expected=c;expected.ram=expected_ram;
        /* Unscoped maintained native algorithm is the baseline; the same
         * supported code/input identity feeds the owned admission/commit. */
        gcn_ipl_spent=0;CHECK(gcn_ipl_font(&expected));expected.downcount-=(s64)gcn_ipl_spent;
        prepared=committed=0;CHECK(gcn_firmware_services_call(&c,c.pc));
        expected.ram=ram;CHECK(!memcmp(&c,&expected,sizeof(c)));
        CHECK(!memcmp(ram,expected_ram,0x1800000u));CHECK(prepared<=2 && committed<=2);
    }
    CPUState c=setup(ram,0);c.cycle_budget=c.cycle_deadline_budget=1;c.downcount=-1;CPUState before=c;
    CHECK(!gcn_firmware_services_call(&c,c.pc) && !memcmp(&c,&before,sizeof(c)));
    /* A declined plan cannot survive the call and consume stale input. */
    ram[0x40000]='Z';memcpy(expected_ram,ram,0x1800000u);CPUState expected=c;expected.ram=expected_ram;
    gcn_ipl_spent=0;CHECK(gcn_ipl_font(&expected));gcn_ipl_spent=0;CHECK(gcn_ipl_font(&c));
    expected.ram=ram;CHECK(!memcmp(&c,&expected,sizeof(c)) && !memcmp(ram,expected_ram,0x1800000u));
    c=setup(ram,0);pages[0x50000>>12]=1;unexpected_reads=0;
    CHECK(gcn_firmware_services_call(&c,c.pc) && !unexpected_reads);
    CHECK(!gcn_firmware_services_failed());puts("owned layout: maintained outputs/CPU/cost, bounded publication, scoped invalidation and write-only ownership pass");
    gcn_native_memory_bind(NULL,NULL,NULL);free(expected_ram);free(ram);return 0;
}
