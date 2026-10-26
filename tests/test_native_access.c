/* SPDX-License-Identifier: MIT */
#include "gcn_donor_memory.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
GcnDonorTiming gcn_donor_timing;
static u32 observed_pc,observed_suffix;
static bool access_ool;
static u64 read_device(CPUState*c,u32 a,u8 n) {
 observed_pc=c->pc;observed_suffix=gcn_donor_timing.cycle_observation_suffix;
 gcn_donor_timing.cycle_deadline_budget=5;
 c->external_addr=a;c->external_rid=n;c->external_read_count++;
 return 0xC1D2E3F412345678ull^(u64)a;
}
static void write_device(CPUState*c,u32 a,u64 v,u8 n) {
 observed_pc=c->pc;observed_suffix=gcn_donor_timing.cycle_observation_suffix;
 gcn_donor_timing.cycle_deadline_budget=5;
 c->external_addr=a;c->external_value=(u32)v;c->external_rid=n;c->external_write_count++;
}
#define ACCESS(N) case N/8: \
 if(write) {if(fast)bw_write##N##_ato(&ool,c,pc,suffix,addr,value);else mem_write##N##_legacy(c,addr,value);} \
 else {if(fast)result=bw_read##N##_ato(&ool,c,pc,suffix,addr);else result=mem_read##N##_legacy(c,addr);}break
static u64 access(CPUState*c,u32 addr,unsigned n,bool write,bool fast,u32 pc,u32 suffix) {
 bool ool=false;u64 result=0,value=0x1020304050607080ull;
 if(!fast){c->pc=pc;gcn_donor_timing.cycle_observation_suffix=suffix;}
 switch(n){ACCESS(8);ACCESS(16);ACCESS(32);ACCESS(64);}
 access_ool=ool;return result;
}
#undef ACCESS
int main(void) {
 CPUState base;if(!cpu_init(&base))return 2;
 u8* second=calloc(1,GC_MAIN_RAM_SIZE);if(!second)return 2;
 base.external_read=read_device;base.external_write=write_device;
 const u32 addresses[]={0,1,0x20,0x80000000u,0x80000001u,0x80000020u,0xC0000020u,0x817ffff8u,0x817ffffcu,0x817ffffdu,0x817fffffu,0x81800000u,0xCC008000u,0xCC006C00u,0x7fffffffu,0xffffffffu};
 unsigned cases=0;
 for(unsigned n=1;n<=8;n*=2)for(unsigned i=0;i<sizeof(addresses)/sizeof(*addresses);i++)for(unsigned k=0;k<8;k++)for(unsigned write=0;write<2;write++) {
  CPUState a=base,b=base;a.pc=b.pc=0x80001230;
  a.reserve_addr=b.reserve_addr=0x80000020;
  a.reserve_valid=b.reserve_valid=(k&1)!=0;
  a.ram_size=b.ram_size=(k&2)?1:GC_MAIN_RAM_SIZE;
  b.ram=second;memcpy(second,a.ram,GC_MAIN_RAM_SIZE);
  u32 addr=addresses[i],pc=0x80001004,suffix=24;
  gcn_watch_lo=0x20;gcn_watch_len=(k&4)?8:0;
  bool should_ool=!gcn_donor_plain(&b,addr,n) || (write && (b.reserve_valid || gcn_watch_len));
  GcnDonorTiming initial={.cycle_budget=1024,.cycle_deadline_budget=1024,.downcount=-32,.cycle_observation_suffix=77};
  gcn_donor_timing=initial;observed_pc=observed_suffix=0;
  gcn_native_code_reset();u64 left=access(&a,addr,n,write,false,pc,suffix);
  u32 left_pc=observed_pc,left_suffix=observed_suffix;GcnDonorTiming timing=gcn_donor_timing;
  bool invalid=gcn_native_code_is_invalid(addr);
  gcn_donor_timing=initial;observed_pc=observed_suffix=0;
  gcn_native_code_reset();u64 right=access(&b,addr,n,write,true,pc,suffix);
  if(left!=right || access_ool!=should_ool ||
     b.pc!=(should_ool?pc:0x80001230) ||
     gcn_donor_timing.cycle_observation_suffix!=(should_ool?suffix:77) ||
     observed_pc!=left_pc || observed_suffix!=left_suffix ||
     invalid!=gcn_native_code_is_invalid(addr)) {fprintf(stderr,"access observation mismatch %08x/%u/%u/%u\n",addr,n,k,write);return 1;}
  /* At the instruction/block observation boundary, the omitted bookkeeping
   * is published exactly as in the baseline. No guest time is changed. */
  b.pc=pc;gcn_donor_timing.cycle_observation_suffix=suffix;b.ram=a.ram;
  if(memcmp(&a,&b,sizeof a)||memcmp(a.ram,second,GC_MAIN_RAM_SIZE)||memcmp(&timing,&gcn_donor_timing,sizeof timing)) {
   fprintf(stderr,"boundary mismatch %08x/%u/%u/%u\n",addr,n,k,write);return 1;
  }
  cases++;
 }
 printf("Deferred native access oracle passed: %u read/write cases; actual bus, PC/suffix observations, deadline changes, RAM aliases, widths, write observers, reservations and dirtiness\n",cases);
 gcn_watch_len=0;
 free(second);cpu_free(&base);return 0;
}
