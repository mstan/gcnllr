/* SPDX-License-Identifier: MIT
 * Actual VI/SI floor vs deadline-backed native reads, with the same writes,
 * controller data, guest timestamps and side-effecting input-buffer reads. */
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "gcnllr/recompcore_video_read.h"
#include "si/si.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define SAMPLES 200000u
typedef struct {
    GcnDeviceDomains domains;GcnVi vi;GcnSi si;
    u64 event_hash;u32 half_events,fields,vi_irq_calls,si_irq_calls;
} Machine;
typedef struct {u32 value;u64 next,event_hash;} Sample;
static void record(Machine* m,u64 value){m->event_hash=(m->event_hash^value)*UINT64_C(0x100000001b3);}
static void vi_irq(void* user,int level){Machine* m=user;++m->vi_irq_calls;record(m,0x100u+level);}
static void si_irq(void* user,int level){Machine* m=user;++m->si_irq_calls;record(m,0x200u+level);}
static void beam(void* user,u32 half,int field){Machine* m=user;++m->half_events;
    record(m,0x1000000u+half+((u64)field<<32));gcn_si_beam_poll(&m->si,half,field);}
static void field(void* user,double period){Machine* m=user;++m->fields;u64 bits;memcpy(&bits,&period,8);record(m,bits);}
static bool advance(void* user,u32 bit,u64 elapsed,u64 now){(void)elapsed;assert(bit==GCN_DOMAIN_VIDEO);gcn_vi_tick(now);return true;}
static u64 deadline(void* user,u32 bit,u64 cursor){Machine* m=user;return bit==GCN_DOMAIN_VIDEO?gcn_vi_deadline_distance(&m->vi,cursor):UINT64_MAX;}
static void vi_write(Machine* m,u64 now,u32 offset,u32 value){
    assert(gcn_domains_observe(&m->domains,GCN_DOMAIN_VIDEO,now));
    gcn_vi_write(&m->vi,NULL,GCN_VI_BASE+offset,value,2);
    gcn_domains_changed(&m->domains,GCN_DOMAIN_VIDEO);
}
static void run(Machine* m,Sample* results,bool native){
    memset(m,0,sizeof(*m));m->event_hash=UINT64_C(0xcbf29ce484222325);
    gcn_vi_init(&m->vi);gcn_si_init(&m->si);
    gcn_vi_set_irq(&m->vi,vi_irq,m);gcn_vi_set_si_poll_hook(&m->vi,beam,m);gcn_vi_set_field_hook(&m->vi,field,m);
    gcn_si_set_irq(&m->si,si_irq,m);
    assert(gcn_domains_init(&m->domains,0,advance,deadline,m));
    gcn_si_write(&m->si,NULL,GCN_SI_BASE+GCN_SI_POLL,37u<<GCN_SI_POLL_X_SHIFT,4);
    gcn_si_write(&m->si,NULL,GCN_SI_BASE+GCN_SI_COMCSR,GCN_SI_CSR_RDSTINTMSK,4);
    u64 now=0;
    for(u32 i=0;i<SAMPLES;i++) {
        now+=(i%23u+1u)*13u;
        /* Normal clock credit retires real events before guest MMIO. */
        assert(gcn_domains_credit(&m->domains,now));
        if(i%20000u==0) {
            vi_write(m,now,GCN_VI_HTR0_LO,(i/20000u)%3u==0?0u:429u+(i/20000u)%7u);
            vi_write(m,now,GCN_VI_CLOCK,(i/20000u)&1u);
            vi_write(m,now,GCN_VI_DI0,0x1001u+(i/20000u)%5u);
        }
        if(i%257u==0) {GcnSiPadInput in={(u16)i,(u8)i,128,128,128,0,0};gcn_si_set_input(&m->si,&in);}
        if(native)assert(gcn_native_video_read_ready(&m->domains,&m->vi,now));
        else assert(gcn_domains_observe(&m->domains,GCN_DOMAIN_VIDEO,now));
        u32 value;
        switch(i%11u) {
        case 0:value=gcn_si_read(&m->si,NULL,GCN_SI_BASE+4,4);break;
        case 1:value=gcn_si_read(&m->si,NULL,GCN_SI_BASE+8,4);break;
        case 2:value=gcn_si_read(&m->si,NULL,GCN_SI_BASE+GCN_SI_COMCSR,4);break;
        case 3:value=gcn_si_read(&m->si,NULL,GCN_SI_BASE+GCN_SI_SISR,4);break;
        case 4:value=gcn_vi_read(&m->vi,NULL,GCN_VI_BASE+GCN_VI_VBEAM,4);break;
        case 5:value=gcn_vi_read(&m->vi,NULL,GCN_VI_BASE+GCN_VI_HBEAM,2);break;
        case 6:value=gcn_vi_read(&m->vi,NULL,GCN_VI_BASE+GCN_VI_HBEAM,1);break;
        default:value=gcn_vi_read(&m->vi,NULL,GCN_VI_BASE+GCN_VI_DI0,4);break;
        }
        if(!native)gcn_domains_changed(&m->domains,GCN_DOMAIN_VIDEO);
        results[i].value=value;results[i].next=gcn_domains_deadline(&m->domains,now);results[i].event_hash=m->event_hash;
    }
    assert(gcn_domains_observe(&m->domains,GCN_DOMAIN_VIDEO,now));
}
int main(void){
    Sample* a=calloc(SAMPLES,sizeof(*a));Sample* b=calloc(SAMPLES,sizeof(*b));assert(a&&b);
    Machine reference,native;run(&reference,a,false);run(&native,b,true);
    for(u32 i=0;i<SAMPLES;i++) {
        if(a[i].value!=b[i].value || a[i].next!=b[i].next || a[i].event_hash!=b[i].event_hash) {
            fprintf(stderr,"sample %u: value %08X/%08X deadline %llu/%llu events %llX/%llX\n",i,a[i].value,b[i].value,
                (unsigned long long)a[i].next,(unsigned long long)b[i].next,
                (unsigned long long)a[i].event_hash,(unsigned long long)b[i].event_hash);abort();
        }
    }
    assert(!memcmp(reference.vi.reg,native.vi.reg,sizeof(reference.vi.reg)));
    assert(reference.half_events==native.half_events && reference.fields==native.fields && native.fields>0);
    assert(reference.vi_irq_calls==native.vi_irq_calls && reference.si_irq_calls==native.si_irq_calls);
    assert(native.domains.services[3]*20<reference.domains.services[3]);
    printf("VI/SI native reads: %u values/deadlines/event traces match, fields=%u services=%llu -> %llu\n",SAMPLES,native.fields,
        (unsigned long long)reference.domains.services[3],(unsigned long long)native.domains.services[3]);
    free(b);free(a);return 0;
}
