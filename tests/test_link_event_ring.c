/* SPDX-License-Identifier: MIT */
/* Retention contract of the always-on Joy Bus record
 * (gcnllr/recompcore_link_events.h, src/recompcore/link_events.h). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/recompcore/link_events.h"

#define CHECK(condition) do { if(!(condition)) { \
    fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#condition); exit(1);} } while(0)

static uint64_t cycle;
static GcnLinkEvent transfer(uint64_t field,uint8_t command,bool ok,uint8_t reason,uint8_t phase) {
    GcnLinkEvent e;
    memset(&e,0,sizeof(e));
    cycle+=1000;
    e.field=field;e.guest_cycle=cycle;e.command=command;e.result=ok;e.reason=reason;
    e.phase_before=e.phase_after=phase;e.rcnt_before=e.rcnt_after=0xc000;e.pc=0x02000100;
    return e;
}
static const GcnLinkEvent* at(const GcnLinkPort* p,uint64_t sequence) {
    return &p->events[(sequence-1)%GCN_LINK_EVENT_CAPACITY];
}

int main(void) {
    static GcnLinkEvents links;
    links.ports=4;
    GcnLinkPort* p=&links.port[1];
    /* Boot transition: waiting -> running is kept in full. */
    gcn_link_transfer(&links,1,transfer(1,0xff,true,0,0));
    CHECK(p->written==1 && (at(p,1)->kept&GCN_LINK_KEPT_FIRST));
    GcnLinkEvent boot=transfer(2,0x14,true,0,4);boot.phase_before=4;boot.phase_after=5;
    gcn_link_transfer(&links,1,boot);
    CHECK(p->written==2 && (at(p,2)->kept&GCN_LINK_KEPT_TRANSITION));
    /* Quiet successes stay aggregated; the last eight stay in full. */
    for(int i=0;i<20;++i)gcn_link_transfer(&links,1,transfer(3+i/4,i&1?0x14:0x15,true,0,5));
    CHECK(p->written==2 && p->recent_count==GCN_LINK_RECENT && p->run_open && p->run.run_count==12);
    /* One missed response: run, eight context transfers, the failure. */
    gcn_link_transfer(&links,1,transfer(9,0x14,false,GCN_LINK_REASON_NAMES-1,5));
    CHECK(p->written==2+1+GCN_LINK_RECENT+1);
    CHECK(at(p,3)->kind==GCN_LINK_EVENT_RUN && at(p,3)->run_count==12);
    CHECK(at(p,3)->run_commands[2]+at(p,3)->run_commands[3]==12);
    for(uint64_t s=4;s<4+GCN_LINK_RECENT;++s)CHECK(at(p,s)->kept==GCN_LINK_KEPT_CONTEXT && at(p,s)->result);
    CHECK(at(p,p->written)->kept&GCN_LINK_KEPT_FAILURE);
    CHECK(p->episode_count==1 && p->episodes[0].open && p->episodes[0].failures==1);
    gcn_link_norep(&links,1,GCN_LINK_EVENT_NOREP_LATCH,9,cycle);
    gcn_link_norep(&links,1,GCN_LINK_EVENT_NOREP_READ,9,cycle+1);
    gcn_link_norep(&links,1,GCN_LINK_EVENT_NOREP_READ,9,cycle+2);
    gcn_link_norep(&links,1,GCN_LINK_EVENT_NOREP_CLEAR,9,cycle+3);
    CHECK(p->norep_latches==1 && p->norep_reads==2 && p->norep_clears==1);
    CHECK(at(p,p->written)->kind==GCN_LINK_EVENT_NOREP_CLEAR && at(p,p->written-1)->kind==GCN_LINK_EVENT_NOREP_READ &&
          at(p,p->written-2)->kind==GCN_LINK_EVENT_NOREP_LATCH);
    CHECK(p->episodes[0].norep_reads==2 && p->episodes[0].norep_clears==1);
    gcn_link_transfer(&links,1,transfer(10,0x14,true,0,5));
    CHECK(at(p,p->written)->kept&GCN_LINK_KEPT_RECOVERY);
    CHECK(!p->episodes[0].open && p->episodes[0].end_field==10 && p->longest_failure_run==1);
    /* Long quiet play: runs close every GCN_LINK_RUN_FIELDS fields. */
    const uint64_t before=p->written;
    for(uint64_t field=11;field<11+GCN_LINK_RUN_FIELDS*3;++field)
        for(int i=0;i<15;++i)gcn_link_transfer(&links,1,transfer(field,0x14,true,0,5));
    CHECK(p->written-before>=2 && p->written-before<=4);
    /* A sustained removal: every failure in full, bounded ring, one episode. */
    GcnLinkEvent removed=transfer(400,0x00,false,2,5);removed.rcnt_before=removed.rcnt_after=0;
    gcn_link_transfer(&links,1,removed);
    for(int i=0;i<5000;++i)gcn_link_transfer(&links,1,transfer(401+i/15,0x00,false,2,5));
    CHECK(p->episode_count==2 && p->episodes[1].open && p->episodes[1].failures==5001);
    CHECK(p->failures==5002 && p->longest_failure_run==5001 && p->failure_reasons[2]==5001);
    CHECK(p->written>GCN_LINK_EVENT_CAPACITY);
    CHECK(at(p,p->written)->kept&GCN_LINK_KEPT_FAILURE);
    /* Other ports are independent. */
    CHECK(links.port[0].written==0 && links.port[2].written==0);
    FILE* file=tmpfile();
    CHECK(file && gcn_link_dump(file,&links));
    const long size=ftell(file);
    rewind(file);
    char* text=calloc((size_t)size+1,1);
    CHECK(text && fread(text,1,(size_t)size,file)==(size_t)size);
    fclose(file);
    CHECK(strstr(text,"\"episode_count\":2"));
    CHECK(strstr(text,"\"not_joy_mode\":5001"));
    CHECK(strstr(text,"\"norep_reads\":2,"));
    free(text);
    puts("link event ring contract: ok");
    return 0;
}
