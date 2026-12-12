/* SPDX-License-Identifier: MIT */
/* Dropped-frame classification (src/recompcore/frame_cost.h) against the
 * real copy geometry the GameCube IPL produces and the cases the definition
 * must and must not record. */
#include <stdbool.h>
#include <stdio.h>
#include "../src/recompcore/frame_cost.h"
#include <stdlib.h>

static unsigned recorded;
static uint64_t last_key;
static uint32_t last_detail;
uint64_t gcn_hitch_now_ns(void) {static uint64_t now;return now+=1000;}
void gcn_hitch_record(uint32_t cause,uint32_t detail,uint64_t key,uint64_t begin_ns,uint64_t end_ns,uint64_t present) {
    (void)begin_ns;(void)end_ns;(void)present;
    if(cause==GCN_HITCH_HELD_FIELD) {++recorded;last_key=key;last_detail=detail;}
}

#define CHECK(condition) do { if(!(condition)) { \
    fprintf(stderr,"%s:%d: %s\n",__FILE__,__LINE__,#condition); exit(1);} } while(0)

enum { STRIDE=1184 };
static uint32_t strided(uint32_t rows) {return (rows-1u)*STRIDE+STRIDE;}

int main(void) {
    static GcnFrameCostRing ring;
    /* IPL double buffer: each frame is rows 0-225, then rows 224-447 two rows
     * later, then a two-row scratch copy outside both framebuffers. */
    const uint32_t a=0x00881860u,b=0x00800040u,scratch=0x0145e6e0u;
    const uint32_t frame=strided(448);
    gcn_frame_display_scanout(&ring,a,frame);
    gcn_frame_display_scanout(&ring,b,frame);
    for(int field=0;field<64;++field) {
        const uint32_t base=(field&1) ? b : a;
        gcn_frame_display_copy(&ring,base,strided(226));
        gcn_frame_display_copy(&ring,base+224u*STRIDE,strided(224));
        gcn_frame_display_copy(&ring,scratch,strided(2));
        gcn_frame_display_scanout(&ring,base,frame);
    }
    CHECK(recorded==0 && ring.display.dropped==0);

    /* A frame overwritten entirely before any scanout is a dropped frame. */
    gcn_frame_display_copy(&ring,a,frame);
    gcn_frame_display_copy(&ring,a,frame);
    CHECK(recorded==1 && last_detail==a);

    /* Two newer strips that together replace every byte also drop it, once. */
    gcn_frame_display_scanout(&ring,a,frame);
    gcn_frame_display_copy(&ring,a,frame);
    const uint64_t lost=ring.display.completed;
    gcn_frame_display_copy(&ring,a,strided(240));
    CHECK(recorded==1);
    gcn_frame_display_copy(&ring,a+240u*STRIDE,strided(208));
    CHECK(recorded==2 && last_key==lost);

    /* An interior overwrite leaves bytes on both sides: not lost. */
    gcn_frame_display_scanout(&ring,a,frame);
    gcn_frame_display_copy(&ring,a,frame);
    gcn_frame_display_copy(&ring,a+100u*STRIDE,strided(20));
    gcn_frame_display_scanout(&ring,a,frame);
    CHECK(recorded==2);

    /* A copy into a framebuffer the VI never scanned is never classified. */
    gcn_frame_display_copy(&ring,0x00400000u,frame);
    gcn_frame_display_copy(&ring,0x00400000u,frame);
    CHECK(recorded==2);
    puts("display copy tracker: ok");
    return 0;
}
