/* SPDX-License-Identifier: MIT */
#ifndef GCNLLR_PIPE_LOG_H
#define GCNLLR_PIPE_LOG_H
#include "recomp_net/packet_pipe.h"
#include <stdio.h>

static inline void log_match_pipe_history(RNetPacketPipe *pipe,const char *source) {
    RNetPipeDepth history[512];
    size_t n=rnet_packet_pipe_history(pipe,history,512),first=n;
    unsigned lines=0;
    while(first && lines<64) {
        const RNetPipeDepth *sample=&history[--first];
        if(sample->incoming>256 || sample->outgoing>256)++lines;
    }
    for(size_t i=first;i<n;++i) {
        const RNetPipeDepth *sample=&history[i];
        if(sample->incoming>256 || sample->outgoing>256)
            fprintf(stderr,"%s pipe sample ms=%llu in=%u out=%u\n",source,
                    (unsigned long long)sample->ms,sample->incoming,sample->outgoing);
    }
}
#endif
