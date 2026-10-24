/* SPDX-License-Identifier: MIT */
#include "debug/rings.h"
#include <stdlib.h>
#include <stdio.h>
#define CHECK(x) do {if(!(x)){fprintf(stderr,"line %d: %s\n",__LINE__,#x);return 1;}} while(0)
int main(void) {
    for(unsigned n=0;n<3;n++) {
        const int enabled=n!=1;
#ifdef _WIN32
        CHECK(!_putenv_s("GCN_DEBUG_HISTORY",enabled ? "1":"0"));
#else
        CHECK(!setenv("GCN_DEBUG_HISTORY",enabled ? "1":"0",1));
#endif
        gcn_rings_init();CHECK(gcn_ring_history_enabled()==enabled);
        gcn_ring_block_ex(0x81300000,0,0,0,0,0,0);
        CHECK(gcn_ring_pc_seen(0x81300000)==enabled);
        CHECK(gcn_ring_block_index()==1 && !gcn_ring_pc_seen(0x81300004));
        /* Publication evidence remains live with detailed CPU history off. */
        gcn_ring_xfb_pub_set(40);CHECK(gcn_ring_xfb_pub_advance()==41 && gcn_ring_xfb_pub_count()==41);
    }
    return 0;
}
