/* SPDX-License-Identifier: MIT
 * DVD audio track control and Nintendo DTK stereo ADPCM. Format and drive
 * semantics cross-checked with Dolphin Core/HW/{StreamADPCM,DVD/DVDInterface}.
 * The cached sector is derived from the mounted disc and never serialized. */
#include "gxruntime/platform.h"

static bool track_range(u64 size,u64 start,u32 length) {
    return length && !(length&31u) && !(start&31u) &&
           start+length<=size && start+length<=UINT32_MAX;
}

static bool disc_stream_valid(const GcnNativePeripheralsState* state) {
    const GcnDiscStream* s=&state->stream;
    if(s->playing>1 || s->stop_at_end>1 || s->sample>=28 || s->phase>=48000 ||
       s->queued>16)return false;
    for(unsigned c=0;c<2;c++) {
        if(s->previous[c]<-32768 || s->previous[c]>32767)return false;
        for(unsigned i=0;i<s->queued;i++)
            if(s->pcm[i][c]<-32768 || s->pcm[i][c]>32767)return false;
    }
    return !s->playing || (state->disc_present && state->streaming_enabled &&
        track_range(state->disc_size,s->start,s->length) &&
        track_range(state->disc_size,s->next_start,s->next_length) &&
        !(s->position&31u) && s->position>=s->start && s->position<s->start+s->length);
}

static void disc_track_begin(GcnDiscStream* s) {
    s->start=s->position=s->next_start;s->length=s->next_length;
    s->sample=0;s->playing=1;
    memset(s->history,0,sizeof(s->history));
}

static DolDiCommandResult disc_stream_command(GcnNativePeripherals* p,DolDiCommand* cmd) {
    if(!can_read(p))return DOL_DI_COMMAND_ERROR;
    if(!p->streaming_enabled){p->drive_error=0x52001;return DOL_DI_COMMAND_ERROR;}
    GcnDiscStream* s=&p->stream;
    const unsigned op=cmd->command[0]>>24,mode=(cmd->command[0]>>16)&255;
    if(cmd->dma || cmd->write || (op==0xe1?mode>1:mode>3)) {
        p->drive_error=0x52400;return DOL_DI_COMMAND_ERROR;
    }
    if(op==0xe2) {
        const u32 status[]={s->playing,(s->position&~0x7fffu)>>2,s->start>>2,s->length};
        *cmd->immediate_data=status[mode];
    } else if(mode) {
        s->playing=s->stop_at_end=s->queued=s->phase=0;
    } else if(!cmd->command[1] && !cmd->command[2]) {
        s->stop_at_end=s->playing;
    } else if(!s->stop_at_end) {
        const u64 start=(u64)cmd->command[1]*4;
        if(!track_range(p->disc_size,start,cmd->command[2])) {
            p->drive_error=0x52100;return DOL_DI_COMMAND_ERROR;
        }
        s->next_start=(u32)start;s->next_length=cmd->command[2];
        if(!s->playing) {
            memset(s->previous,0,sizeof(s->previous));
            s->phase=0;disc_track_begin(s);
        }
    }
    return DOL_DI_COMMAND_COMPLETE;
}

static int disc_clip(int x) {return x<-32768?-32768:x>32767?32767:x;}

static int disc_sample(int32_t history[2],u8 header,unsigned nibble) {
    static const int coeff[4][2]={{0,0},{60,0},{115,-52},{98,-55}};
    const unsigned index=header>>4;
    const int* c=coeff[index<4?index:0];
    const int64_t estimate=((int64_t)c[0]*history[0]+(int64_t)c[1]*history[1]+32)>>6;
    const int base=estimate<-2097152?-2097152:estimate>2097151?2097151:(int)estimate;
    const int residual=((int)(nibble^8u)-8)*4096;
    history[1]=history[0];
    history[0]=base+64*(residual>>(header&15));
    return disc_clip(history[0]>>6);
}

static bool disc_tick(GcnNativePeripherals* p,u32 volume,u32 rate,u32 hz,bool dma) {
    GcnDiscStream* s=&p->stream;
    if(s->position-p->cache_start>=p->cache_size) {
        p->cache_start=s->position;
        const u32 left=s->start+s->length-s->position;
        p->cache_size=left<sizeof(p->stream_cache)?left:sizeof(p->stream_cache);
        if(!seek_disc(p->disc,s->position) ||
           fread(p->stream_cache,1,p->cache_size,p->disc)!=p->cache_size) {
            p->cache_size=0;p->drive_error=0x31100;
            fprintf(stderr,"[native-di] stream read failed at %08X\n",s->position);
            return false;
        }
    }
    const u8* block=p->stream_cache+(s->position-p->cache_start);
    const u8 pair=block[4+s->sample];
    int next[2];
    for(unsigned c=0;c<2;c++) {
        const int sample=disc_sample(s->history[c],block[c],(pair>>(4*c))&15u);
        next[c]=sample*(int)((volume>>(8*c))&255)/255;
    }
    /* Output at AID rate even for a 48 kHz track over 32 kHz effects.
     * At most one eight-frame DMA interval plus fractional carry is live. */
    s->phase+=rate;
    while(s->phase>=hz) {
        s->phase-=hz;
        if(s->queued==16)return false;
        for(unsigned c=0;c<2;c++)
            s->pcm[s->queued][c]=next[c]+(int)(((int64_t)s->previous[c]-next[c])*s->phase/rate);
        ++s->queued;
    }
    memcpy(s->previous,next,sizeof(next));
#if GCNLLR_DEVELOPMENT
    static bool reported_mix;
    if(!reported_mix && s->position-s->start>=32768 && (next[0] || next[1])) {
        reported_mix=true;
        fprintf(stderr,"[native-di] audible stream %08X at %08X rate=%u output=%u dma=%u\n",
                s->start,s->position,hz,rate,dma);
    }
#endif
    if(++s->sample==28) {
        s->sample=0;s->position+=32;
        if(s->position==s->start+s->length) {
            disc_track_begin(s);
            if(s->stop_at_end)s->playing=s->stop_at_end=0;
        }
    }
    if(!dma && (s->queued>=8 || !s->playing)) {
        int16_t out[32];
        for(unsigned i=0;i<s->queued;i++)for(unsigned c=0;c<2;c++)out[2*i+c]=(int16_t)s->pcm[i][c];
        dol_platform_audio_push(out,s->queued);s->queued=0;
    }
    return true;
}

bool gcn_disc_audio(void* user,u32 ticks,u32 control,u32 volume,u32 rate,bool dma,u8* bytes,u32 frames) {
    GcnNativePeripherals* p=user;
    GcnDiscStream* s=&p->stream;
    while(s->playing && ticks--)if(!disc_tick(p,volume,rate,(control&2)?48000:32000,dma))return false;
    if(!frames || !s->queued)return true;
    const unsigned n=s->queued<frames?s->queued:frames;
    for(unsigned i=0;i<n;i++)for(unsigned c=0;c<2;c++) {
        u8* target=bytes+i*4+c*2;
        const int old=(int16_t)((target[0]<<8)|target[1]);
        const unsigned mixed=(uint16_t)disc_clip(old+s->pcm[i][c]);
        target[0]=(u8)(mixed>>8);target[1]=(u8)mixed;
    }
    s->queued-=n;
    memmove(s->pcm,s->pcm+n,s->queued*sizeof(s->pcm[0]));
    return true;
}
