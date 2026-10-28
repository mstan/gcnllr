/* SPDX-License-Identifier: MIT */
/* Pure whole-call store forwarding: real header, independent byte oracle. */
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <stdio.h>
typedef uint8_t u8;typedef uint32_t u32;typedef uint64_t u64;
#define GX_RUN static inline
#define GX_MAX_STORES 256u
#define GC_RAM_BASE 0x80000000u
#define GCN_GX_CODE_FIRST 0x81340000u
#define GCN_GX_CODE_END 0x81350000u
typedef struct {u32 address,size;u64 old;} GxUndo;
typedef struct {GxUndo undo[GX_MAX_STORES];} GxLog;
typedef struct {void* cpu;GxLog* log;u8* ram;u32 ram_size,stores;bool bad;struct {bool bad;} fp;} GxRun;
static unsigned preparations;
static bool gx_ram(GxRun* s,u32 a,u32 n){return a>=GC_RAM_BASE && n<=s->ram_size && a-GC_RAM_BASE<=s->ram_size-n;}
static u8* gx_observed(GxRun* s,u32 a,u32 n){return gx_ram(s,a,n)?s->ram+a-GC_RAM_BASE:NULL;}
static bool gcn_ipl_writing(void* c,u32 a,u32 n){(void)c;(void)a;(void)n;++preparations;return true;}
#include "../src/firmware_services/native_gx_staged.h"
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}}while(0)
int main(void) {
    u8 actual[512],oracle[512],initial[512];GxLog log;
    for(unsigned i=0;i<sizeof(actual);i++)actual[i]=oracle[i]=initial[i]=(u8)i;
    GxRun run={.log=&log,.ram=actual,.ram_size=sizeof(actual)};
    const struct {u32 at,size;u64 value;} writes[]={
        {4,4,0x11223344},{5,1,0xab},{2,8,0x123456789abcdef0ull},
        {9,2,0x9876},{7,4,0xfedcba98},{0,1,0xff},{15,2,0xabcd},{16,4,0x12345678}};
    for(unsigned i=0;i<sizeof(writes)/sizeof(*writes);i++) {
        const u32 a=writes[i].at,n=writes[i].size;const u64 v=writes[i].value;
        gcn_gx_staged_store(&run,GC_RAM_BASE+a,v,n);
        for(u32 j=0;j<n;j++)oracle[a+j]=(u8)(v>>((n-j-1)*8));
        CHECK(!memcmp(actual,initial,sizeof(actual)) && !run.bad);
        for(u32 address=0;address<24;address++)for(u32 width=1;width<=8;width*=2) {
            u64 expected=0;for(u32 j=0;j<width;j++)expected=(expected<<8)|oracle[address+j];
            CHECK(gcn_gx_staged_load(&run,GC_RAM_BASE+address,width)==expected);
        }
    }
    CHECK(gcn_gx_staged_commit(&run));CHECK(!memcmp(actual,oracle,sizeof(actual)));
    CHECK(preparations==3); /* [0,1), [2,11), [15,20), no invented holes. */
    run.stores=0;run.bad=false;gcn_gx_staged_store(&run,GC_RAM_BASE+512,1,1);
    CHECK(run.bad && run.stores==0 && !memcmp(actual,oracle,sizeof(actual)));
    return 0;
}
