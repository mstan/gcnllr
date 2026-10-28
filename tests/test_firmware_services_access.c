/* SPDX-License-Identifier: MIT */
#include "compat.h"
#include <stdio.h>
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
static unsigned writes,journals,observations,external;
static u32 address,size;
static bool allow_write=true;
static bool writing(void* u,CPUState* c,u32 a,u32 n) {
    (void)u;(void)c;++writes;address=a;size=n;return allow_write;
}
static void journal(u32 a,u32 n,void* u) {(void)u;++journals;address=a;size=n;}
static void bus(CPUState* c,u32 a,u64 v,u8 n) {(void)c;(void)a;(void)v;(void)n;++external;}
static bool observe(void* u,u32 a,u32 n,bool store) {
    ++observations;address=a;size=n;
    if(!store)return false;
    ((u8*)u)[a>>GCN_NATIVE_MEMORY_PAGE_SHIFT]=0;return true;
}
int main(void) {
    CPUState c;CHECK(cpu_init(&c));c.external_write=bus;
    GcnFirmwareServices config={0};config.writing=writing;gcn_firmware_services_bind(&config);
    g_mem_write_journal=journal;
    c.reserve_valid=true;c.reserve_addr=0xc001001cu;
    mem_write32(&c,0x80010000u,0x12345678u);
    CHECK(read_be32(c.ram+0x10000)==0x12345678 && !c.reserve_valid);
    CHECK(writes==1 && journals==1 && address==0x10000 && size==4);
    c.reserve_valid=true;c.reserve_addr=0x80010020u;
    mem_write16(&c,0xc001001eu,0xabcd);
    CHECK(read_be16(c.ram+0x1001e)==0xabcd && c.reserve_valid);
    mem_write8(&c,0x80010020u,0xef);CHECK(c.ram[0x10020]==0xef && !c.reserve_valid);
    CHECK(writes==3 && journals==3);
    // Aliases, unaligned accesses, MMIO and physical bus addresses retain the
    // checked path. The fast provider cannot silently reinterpret a bus access.
    g_ppc_guest_aliases_overlap_mem1=true;
    CHECK(gcn_ipl_span(&c,0x80010000u,4)==c.ram+0x10000);
    mem_write32(&c,0x80010024u,0x11223344);g_ppc_guest_aliases_overlap_mem1=false;
    mem_write16(&c,0x80010029u,0x5566);
    CHECK(read_be32(c.ram+0x10024)==0x11223344 && read_be16(c.ram+0x10029)==0x5566);
    CHECK(!gcn_ipl_span(&c,0x10000u,4));
    CHECK(!gcn_ipl_span(&c,0x817fffffu,4));
    mem_write32(&c,0xcc008000u,0x1234);mem_write8(&c,0x10000u,1);
    CHECK(external==2 && writes==5 && journals==5);
    u8 pages[GCN_NATIVE_MEMORY_PAGE_COUNT]={0};pages[0x10000>>GCN_NATIVE_MEMORY_PAGE_SHIFT]=1;
    gcn_native_memory_bind(pages,observe,pages);
    mem_write32(&c,0x80010000u,0x98765432);
    CHECK(observations==1 && writes==6 && journals==6 && address==0x10000 && size==4);
    CHECK(read_be32(c.ram+0x10000)==0x98765432);
    gcn_native_memory_bind(NULL,NULL,NULL);
    allow_write=false;mem_write8(&c,0x80010000u,0);
    CHECK(c.ram[0x10000]==0x98 && journals==6 && writes==7);
    CHECK(gcn_firmware_services_failed() && (c.exception&PPC_EXC_PROGRAM));
    g_mem_write_journal=NULL;cpu_free(&c);return 0;
}
