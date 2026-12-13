/* SPDX-License-Identifier: MIT */
/* Frame-cost sub-phases and stage counters (src/recompcore/frame_cost.h):
 * every tick lands in exactly one phase, the eleven published buckets fold
 * the sub-phases into their parents, and stage counters publish deltas. */
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../src/recompcore/frame_cost.h"

uint64_t gcn_hitch_now_ns(void) {static uint64_t now;return now+=1000;}
void gcn_hitch_record(uint32_t cause,uint32_t detail,uint64_t key,uint64_t begin_ns,uint64_t end_ns,uint64_t present) {
    (void)cause;(void)detail;(void)key;(void)begin_ns;(void)end_ns;(void)present;
}
const char* gcn_hitch_cause_name(uint32_t cause) {return cause==GCN_HITCH_READBACK ? "copy_readback" : "other";}

#define CHECK(condition) do { if(!(condition)) { \
    fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#condition); exit(1);} } while(0)

static void spin(void) {
    const uint64_t begin=gcn_frame_now();
    while(gcn_frame_now()-begin<2000) {}
}

int main(void) {
    static GcnFrameCostRing ring;
    gcn_frame_cost_init(&ring);
    CHECK(gcn_frame_parent(GCN_FRAME_LINK)==GCN_FRAME_DEVICE);
    CHECK(gcn_frame_parent(GCN_FRAME_LINK_ADVANCE)==GCN_FRAME_DEVICE);
    CHECK(gcn_frame_parent(GCN_FRAME_FIELD_SERVICE)==GCN_FRAME_PRESENT);
    CHECK(gcn_frame_parent(GCN_FRAME_HANDHELD_ADVANCE)==GCN_FRAME_PRESENT);
    CHECK(gcn_frame_parent(GCN_FRAME_HANDHELD_DRAW)==GCN_FRAME_PRESENT);
    CHECK(gcn_frame_parent(GCN_FRAME_HANDHELD_AUDIO)==GCN_FRAME_PRESENT);
    for(unsigned phase=0;phase<GCN_FRAME_TOP_PHASE_COUNT;++phase)
        CHECK(gcn_frame_parent((GcnFramePhase)phase)==(GcnFramePhase)phase);

    GcnFrameWork work;
    memset(&work,0,sizeof(work));
    work.stage.link_transfers_1=10;work.stage.gx_palette_conversions=7;work.stage.span_ns[GCN_HITCH_READBACK]=50;
    work.stage.spans[GCN_HITCH_READBACK]=1;
    gcn_frame_publish(&ring,1,0,work);

    /* Nested scoped switches as the machine performs them. */
    const uint64_t start=ring.cursor;
    gcn_frame_phase(&ring,GCN_FRAME_GUEST);spin();
    GcnFramePhase previous=gcn_frame_phase(&ring,GCN_FRAME_LINK);spin();
    gcn_frame_phase(&ring,GCN_FRAME_LINK_ADVANCE);spin();
    gcn_frame_phase(&ring,GCN_FRAME_LINK);spin();
    gcn_frame_phase(&ring,previous);spin();
    previous=gcn_frame_phase(&ring,GCN_FRAME_PRESENT);spin();
    GcnFramePhase service=gcn_frame_phase(&ring,GCN_FRAME_FIELD_SERVICE);spin();
    GcnFramePhase gx=gcn_frame_phase(&ring,GCN_FRAME_GX);spin();
    gcn_frame_phase(&ring,gx);spin();
    gcn_frame_phase(&ring,service);spin();
    GcnFramePhase handheld=gcn_frame_phase(&ring,GCN_FRAME_HANDHELD_ADVANCE);spin();
    gcn_frame_phase(&ring,GCN_FRAME_HANDHELD_DRAW);spin();
    gcn_frame_phase(&ring,GCN_FRAME_HANDHELD_AUDIO);spin();
    gcn_frame_phase(&ring,handheld);spin();
    gcn_frame_phase(&ring,previous);spin();

    work.stage.link_transfers_1=25;work.stage.gx_palette_conversions=9;work.stage.span_ns[GCN_HITCH_READBACK]=80;
    work.stage.spans[GCN_HITCH_READBACK]=3;
    gcn_frame_publish(&ring,2,0,work);
    const uint64_t wall=gcn_frame_ns(&ring,ring.cursor-start);
    const GcnFrameCost* s=&ring.samples[2];
    CHECK(s->field==2);
    uint64_t split=0,top[GCN_FRAME_TOP_PHASE_COUNT],folded=0;
    for(unsigned phase=0;phase<GCN_FRAME_PHASE_COUNT;++phase) {
        split+=s->phase_ns[phase];
        CHECK(s->phase_ns[phase]>0 || phase==GCN_FRAME_HOST || phase==GCN_FRAME_DEVICE ||
              phase==GCN_FRAME_GX_DRAIN || phase==GCN_FRAME_COPY || phase==GCN_FRAME_AUDIO_PRESENT ||
              phase==GCN_FRAME_DEBUG || phase==GCN_FRAME_PACING || phase==GCN_FRAME_NETPLAY);
    }
    gcn_frame_top_phases(s,top);
    for(unsigned phase=0;phase<GCN_FRAME_TOP_PHASE_COUNT;++phase)folded+=top[phase];
    CHECK(split==folded);
    /* Per-phase ns rounding only: one ns per phase at most. */
    CHECK(split<=wall && wall-split<=GCN_FRAME_PHASE_COUNT);
    CHECK(top[GCN_FRAME_DEVICE]==s->phase_ns[GCN_FRAME_DEVICE]+s->phase_ns[GCN_FRAME_LINK]+
          s->phase_ns[GCN_FRAME_LINK_ADVANCE]);
    CHECK(top[GCN_FRAME_PRESENT]==s->phase_ns[GCN_FRAME_PRESENT]+s->phase_ns[GCN_FRAME_FIELD_SERVICE]+
          s->phase_ns[GCN_FRAME_HANDHELD_ADVANCE]+s->phase_ns[GCN_FRAME_HANDHELD_DRAW]+
          s->phase_ns[GCN_FRAME_HANDHELD_AUDIO]);
    CHECK(s->work.stage.link_transfers_1==15 && s->work.stage.gx_palette_conversions==2);
    CHECK(s->work.stage.span_ns[GCN_HITCH_READBACK]==30 && s->work.stage.spans[GCN_HITCH_READBACK]==2);

    /* A counter that goes backwards (renderer restart) publishes zero. */
    work.stage.gx_palette_conversions=1;
    gcn_frame_publish(&ring,3,0,work);
    CHECK(ring.samples[3].work.stage.gx_palette_conversions==0);

    FILE* file=tmpfile();
    CHECK(file);
    gcn_frame_cost_dump(file,&ring);
    const long size=ftell(file);
    CHECK(size>0);
    rewind(file);
    char* text=calloc((size_t)size+1,1);
    CHECK(text && fread(text,1,(size_t)size,file)==(size_t)size);
    fclose(file);
    CHECK(strstr(text,"\"split\":{\"host_ns\":"));
    CHECK(strstr(text,"\"link_advance_ns\":"));
    CHECK(strstr(text,"\"handheld_audio_ns\":"));
    CHECK(strstr(text,"\"stage\":{\"link_transfers_1\":15,"));
    CHECK(strstr(text,"\"span_copy_readback_ns\":30,\"span_copy_readback_count\":2"));
    CHECK(strstr(text,"\"present_ns\":"));
    free(text);
    puts("frame cost split contract: ok");
    return 0;
}
