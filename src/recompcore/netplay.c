/* SPDX-License-Identifier: MIT */
#include "netplay.h"
#include "netplay_pipe_log.h"
#include "recomp_net/startup_profiles.h"
#include <SDL3/SDL_cpuinfo.h>
#include <SDL3/SDL_timer.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool parse_u32(const char* text, int base, rnet_u32* out) {
    char* end;
    if(!text[0] || text[0]=='-')return false;
    const unsigned long long value=strtoull(text,&end,base);
    if(*end || value>UINT32_MAX)return false;
    *out=(rnet_u32)value;
    return true;
}

enum { PadBytes = 8, MouseBytes = 22 };
_Static_assert(MouseBytes <= RNET_INPUT_MAX, "Mouse input must fit in one Recomp Net sample");

static void put_float(rnet_u8* bytes, float value) {
    rnet_u32 bits;
    memcpy(&bits, &value, sizeof(bits));
    bytes[0] = (rnet_u8)(bits >> 24);
    bytes[1] = (rnet_u8)(bits >> 16);
    bytes[2] = (rnet_u8)(bits >> 8);
    bytes[3] = (rnet_u8)bits;
}

static float get_float(const rnet_u8* bytes) {
    const rnet_u32 bits = (rnet_u32)bytes[0] << 24 | (rnet_u32)bytes[1] << 16 |
        (rnet_u32)bytes[2] << 8 | bytes[3];
    float value;
    memcpy(&value, &bits, sizeof(value));
    return isfinite(value) ? value : 0.f;
}

static void sample_local(rnet_u32 tick,RNetInputSample* sample,void* context) {
    GcnNetplay* net=context;
#ifdef GCNLLR_RECOMP_LOCAL
    if(net->mode==RNET_SYNC_LOCAL_V4) {
        /* Sample only when the live tip advances. Repeated polls during
         * waits and corrections must not consume relative mouse motion. */
        if(net->sample_live)net->sample_live(net->sample_context);
        memset(sample,0,sizeof(*sample));
        sample->tick=tick;sample->valid=1;sample->size=GCN_NETPLAY_ROW_BYTES;
        if(!gcn_netplay_row_pack(sample->bytes,&net->local_pad,net->local_connected,
                               &net->local_mouse,net->local_mouse_enabled))net->input_failed=true;
        return;
    }
#endif
    const GcnllrPad* pad=&net->local_pad;
    sample->tick=tick;
    sample->valid=1;
    sample->size=PadBytes;
    sample->bytes[0]=(rnet_u8)(pad->buttons>>8);
    sample->bytes[1]=(rnet_u8)pad->buttons;
    sample->bytes[2]=(rnet_u8)pad->stick_x;
    sample->bytes[3]=(rnet_u8)pad->stick_y;
    sample->bytes[4]=(rnet_u8)pad->substick_x;
    sample->bytes[5]=(rnet_u8)pad->substick_y;
    sample->bytes[6]=pad->trigger_l;
    sample->bytes[7]=pad->trigger_r;
    if(net->local_mouse_enabled) {
        sample->size=MouseBytes;
        put_float(sample->bytes+8, net->local_mouse.yaw);
        put_float(sample->bytes+12, net->local_mouse.pitch);
        put_float(sample->bytes+16, net->local_mouse.strafe);
        sample->bytes[20]=(rnet_u8)(net->local_mouse.visor_step+1);
        sample->bytes[21]=(rnet_u8)(net->local_mouse.lock_on!=0);
    }
}

static void apply_inputs(GcnNetplay* net,const RNetInputSample* slots,int count) {
    net->mouse_slots=0;
    for(int i=0;i<count;i++) {
        const RNetInputSample* input=&slots[i];
        GcnllrPad* pad=&net->pads[i];
        *pad=gcn_netplay_neutral_pad();
        if(input->size!=PadBytes && input->size!=MouseBytes)continue;
        const rnet_u8* bytes=input->bytes;
        pad->buttons=(rnet_u32)bytes[0]<<8 | bytes[1];
        pad->stick_x=(int8_t)bytes[2];pad->stick_y=(int8_t)bytes[3];
        pad->substick_x=(int8_t)bytes[4];pad->substick_y=(int8_t)bytes[5];
        pad->trigger_l=bytes[6];pad->trigger_r=bytes[7];
        if(input->size==MouseBytes) {
            net->mouse[i]=(GcnllrKeyboardMouseInput){
                .yaw=get_float(bytes+8), .pitch=get_float(bytes+12),
                .strafe=fmaxf(-1.f,fminf(1.f,get_float(bytes+16))),
                .visor_step=bytes[20]<=2 ? (int)bytes[20]-1 : 0, .lock_on=bytes[21]!=0};
            net->mouse_slots|=(unsigned char)(1u<<i);
        }
    }
}

/* The agreed seat samples enter the guest through the machine's one pad
 * admission (title tick P), which the Gameplay Diagnostics session records;
 * keyboard/mouse samples are recorded where title code reads them. */
static void publish(rnet_u32 tick,const RNetInputSample* slots,int count,void* context) {
    (void)tick;
    apply_inputs(context,slots,count);
}

static RNetProfileCaps execution_capabilities(void) {
#ifdef GCNLLR_RECOMP_ROLLBACK
    RNetProfileCaps caps={.backends=2,.profiles=1}; /* block-native checkpoint simulation */
#else
    RNetProfileCaps caps={.backends=1,.profiles=1}; /* qualified function-native CPU */
#endif
#if defined(__x86_64__) || defined(_M_X64)
    caps.architecture=1;
#elif defined(__aarch64__) || defined(_M_ARM64)
    caps.architecture=2;
#endif
    if(SDL_HasSSE2())caps.cpu_features|=1;
    if(SDL_HasAVX2())caps.cpu_features|=2;
    if(SDL_HasNEON())caps.cpu_features|=4;
    return caps;
}

bool gcn_netplay_open(GcnNetplay* net,const char* const args[7],bool blank_card,bool playback) {
    const size_t count=strlen(args[3]);
    const size_t identity_length=strlen(args[6]);
    char wire_identity[9]={0};
    if((identity_length>8 && identity_length!=64) ||
       strspn(args[6],"0123456789abcdefABCDEF")!=identity_length)return false;
    memcpy(wire_identity,args[6],identity_length<8 ? identity_length : 8);
    rnet_u32 id,slot,delay,identity;
    if(count<2 || count>4 || !parse_u32(args[0],10,&id) || !id ||
       !parse_u32(args[1],10,&slot) || slot>=count ||
       !parse_u32(args[2],10,&delay) || delay<2 || delay>20 ||
       !parse_u32(wire_identity,16,&identity) || !identity ||
       (!playback && !args[4][0] && !net->pipe_handles[0]))
        return false;
    const char* aspect=getenv("GCNLLR_NETPLAY_ASPECT");
    net->aspect_width=16;
    net->aspect_height=9;
    if(aspect && strcmp(aspect,"16:9")) {
        if(!strcmp(aspect,"4:3")) {
            net->aspect_width=4;
            net->aspect_height=3;
        } else if(!strcmp(aspect,"21:9"))net->aspect_width=21;
        else if(!strcmp(aspect,"32:9"))net->aspect_width=32;
        else {
            fprintf(stderr,"[netplay] invalid independent view aspect\n");
            return false;
        }
    }
    unsigned used=0;
    for(size_t i=0;i<count;i++) {
        const unsigned port=(unsigned)(args[3][i]-'0');
        if(port>=4 || (used&(1u<<port)))return false;
        net->ports[i]=(unsigned char)port;
        net->pads[i]=gcn_netplay_neutral_pad();
        used|=1u<<port;
        identity=(identity^port)*16777619u;
    }
    /* Version the fixed initial bytes independently of the user's build ID. */
    if(blank_card)identity=(identity^0x43415231u)*16777619u;
    net->count=(unsigned char)count;
    net->local_slot=(unsigned char)slot;
    if(playback) {
        /* Session playback supplies every seat; the session header already
         * matched this build, disc, seats and cold-start card. */
        net->input_playback=true;
        return true;
    }
    RNetConfig config;
    rnet_config_init_defaults(&config);
    config.slot_count=net->count;
    config.local_slot=net->local_slot;
    config.input_delay=(rnet_u8)delay;
    config.session_id=id;
    const RNetHostVTable host={.sample_local=sample_local,.publish=publish,.ctx=net};
    const RNetProfileCaps caps=execution_capabilities();
    net->session=rnet_session_create(&config,&host);
    if(!net->session)return false;
    int profile_result;
#ifdef GCNLLR_RECOMP_LOCAL
    net->mode=RNET_SYNC_LOCAL_V4;
    rnet_u8 digest[32]={0};
    if(identity_length==64)for(unsigned i=0;i<32;i++) {
        unsigned byte;
        if(sscanf(args[6]+2*i,"%2x",&byte)!=1)goto failed;
        digest[i]=(rnet_u8)byte;
    }
    identity=(identity^GCN_NETPLAY_ROW_VERSION)*16777619u;
    profile_result=rnet_experiment_profiles_begin_full(net->session,identity ? identity : 1,&caps,
                                                       net->mode,identity_length==64?digest:NULL);
#else
    profile_result=rnet_session_profiles_begin(net->session,identity ? identity : 1,&caps);
#endif
    if(profile_result) {
        fprintf(stderr,"[netplay] simulation profile registration failed\n");
        goto failed;
    }
    int opened;
    if(net->pipe_handles[0]) {
        /* The launcher holds the ICE links (host hub or guest) and relays
         * every datagram; this process opens no socket. */
        rnet_u32 input,output;
        if(!net->pipe_handles[1] || !parse_u32(net->pipe_handles[0],10,&input) ||
           !parse_u32(net->pipe_handles[1],10,&output)) {
            fprintf(stderr,"[netplay] invalid launcher pipe handles\n");
            goto failed;
        }
        net->pipe=rnet_packet_pipe_open_buffered((uintptr_t)input,(uintptr_t)output,2);
        if(!net->pipe) {
            fprintf(stderr,"[netplay] could not open the launcher's match pipe\n");
            goto failed;
        }
        const RNetPacketTransport transport=rnet_packet_pipe_transport(net->pipe);
        opened=rnet_session_start_external(net->session,&transport);
        if(!opened && net->mode!=RNET_SYNC_LOCAL_V4) {
            net->driver=rnet_driver_start(net->session,1);
            if(!net->driver) {
                fprintf(stderr,"[netplay] could not start match network thread\n");
                goto failed;
            }
            net->session=NULL; /* exclusively owned by the driver until it joins */
            fprintf(stderr,"[netplay] transport=launcher ICE relay, threaded\n");
        }
    } else {
        opened=count>2 && slot==0 && !args[5][0]
            ? rnet_session_start_lan_hub(net->session,args[4])
            : rnet_session_start_lan(net->session,args[4],args[5]);
    }
    if(opened) {
        fprintf(stderr,"[netplay] transport initialization failed\n");
        goto failed;
    }

#ifdef GCNLLR_RECOMP_LOCAL
    if(!rnet_local_enable_packet_worker(net->session))goto failed;
    fprintf(stderr,"[netplay] local rollback enabled\n");
#endif
    fprintf(stderr,"[netplay] seat=%u port=%u players=%u input-delay=%u\n",
            net->local_slot+1,net->ports[slot]+1,net->count,config.input_delay);
    if(blank_card)fprintf(stderr,"[netplay] Slot A: formatted volatile 251-block card\n");
    return true;
failed:
    gcn_netplay_close(net);
    return false;
}

void gcn_netplay_close(GcnNetplay* net) {
    net->input_playback=false;
    if(net->driver) {
        rnet_driver_close(net->driver);
        net->driver=NULL;
    }
    if(net->session) {
        rnet_session_send_bye(net->session);
        rnet_session_destroy(net->session);
        net->session=NULL;
    }
    /* After the session: it may send its bye through the pipe. */
    if(net->pipe) {
        const RNetPacketPipeStats stats=rnet_packet_pipe_stats(net->pipe);
        fprintf(stderr,"[netplay] pipe closed peak in=%u out=%u error=%d at=%llu ms\n",
                stats.peak_in,stats.peak_out,stats.error,(unsigned long long)stats.failure_ms);
        log_match_pipe_history(net->pipe,"[netplay]");
        rnet_packet_pipe_close(net->pipe);
        net->pipe=NULL;
    }
}

static RNetDriverStatus snapshot(GcnNetplay* net) {
    if(net->driver)return rnet_driver_status(net->driver,15000);
    RNetSession* s=net->session;
    RNetDriverStatus st={0};
    st.tick=rnet_session_sim_tick(s);
    st.running=rnet_session_is_running(s);
    st.failed=rnet_session_transport_failed(s);
    st.desync=rnet_session_input_desync(s,&st.desync_tick,&st.local_hash,&st.remote_hash);
    st.mismatch=rnet_session_peer_wire_version_mismatch(s);
    st.gone=rnet_session_peer_gone_mask(s);
    st.silent=rnet_session_disconnected_peers(s,15000)&~st.gone;
    return st;
}

static int session_error(GcnNetplay* net,RNetDriverStatus st) {
    const unsigned lost=rnet_packet_pipe_lost_mask(net->pipe);
    if(st.gone) {
        for(unsigned i=0;i<net->count;i++)if(st.gone&(1u<<i))
            fprintf(stderr,"[netplay] peer left the match (player %u)\n",i+1);
        return GCN_NETPLAY_PEER_LEFT;
    }
    if(net->pipe) {
        const RNetPacketPipeStats stats=rnet_packet_pipe_stats(net->pipe);
        const unsigned peak=stats.peak_in>stats.peak_out ? stats.peak_in : stats.peak_out;
        if(stats.error && (st.failed || (stats.error!=RNET_PIPE_IO && stats.error!=RNET_PIPE_CLOSED))) {
            log_match_pipe_history(net->pipe,"[netplay]");
            const unsigned code=rnet_packet_pipe_os_error(net->pipe);
            fprintf(stderr,"[netplay] pipe %s failed error=%d at=%llu ms peak in=%u out=%u os_error=%u (%s)\n",
                    stats.writing ? "write" : "read",stats.error,
                    (unsigned long long)stats.failure_ms,stats.peak_in,stats.peak_out,code,rnet_packet_pipe_os_reason(code));
            return -1;
        }
        if(peak>RNET_PACKET_PIPE_CAPACITY && peak>net->reported_backlog*2u) {
            net->reported_backlog=peak;
            fprintf(stderr,"[netplay] pipe backlog peak in=%u out=%u tick=%u\n",
                    stats.peak_in,stats.peak_out,st.tick);
        }
    }
    if(st.expired || st.failed) {
        fprintf(stderr,"[netplay] the match connection failed\n");
        return -1;
    }
    if(st.desync) {
        fprintf(stderr,"[netplay] input disagreement tick=%u local=%08x remote=%08x\n",
                st.desync_tick,st.local_hash,st.remote_hash);
        return -1;
    }
    if(st.mismatch) {
        fprintf(stderr,"[netplay] incompatible Recomp Net protocol\n");
        return -1;
    }
    if(st.silent || lost) {
        for(unsigned i=0;i<net->count;i++)if((st.silent|lost)&(1u<<i))
            fprintf(stderr,"[netplay] peer disconnected (player %u, %s)\n",i+1,
                    (lost&(1u<<i)) ? "link failed" : "silent");
        return -1;
    }
    return 0;
}

int gcn_netplay_ready(GcnNetplay* net) {
    if(net->input_playback)return 1;
    RNetDriverStatus st;
    if(net->driver)rnet_driver_ready(net->driver,&st);
    else {
        rnet_session_pump(net->session);
        st=snapshot(net);
        st.profiles=rnet_session_profiles_status(net->session,&st.profile,&st.transcript);
    }
    if(session_error(net,st))return -1;
    if(st.profiles<0) {
        fprintf(stderr,"[netplay] incompatible execution profiles or game build\n");
        return -1;
    }
    if(!st.profiles || !st.running) {
        const unsigned long long now=SDL_GetTicks();
        if(!net->next_report_ms) {
            net->startup_ms=now;
            net->next_report_ms=now+5000;
        }
        if(now>=net->next_report_ms) {
            if(!net->driver) {
                RNetSessionStats stats;
                rnet_session_get_stats(net->session,&stats);
                st.rx=stats.packets_rx;
                st.tx=stats.input_bundle_sends;
            }
            fprintf(stderr,"[netplay] waiting for startup phase=%d rx=%u tx=%u elapsed=%llu ms\n",
                    st.phase,st.rx,st.tx,now-net->startup_ms);
            net->next_report_ms=now+5000;
        }
        if(now-net->startup_ms>=120000) {
            fprintf(stderr,"[netplay] startup agreement timed out after 120 seconds\n");
            return -1;
        }
        return 0;
    }
    net->next_report_ms=0;
    fprintf(stderr,"[netplay] startup agreed profile=%u transcript=%08x\n",st.profile,st.transcript);
    return 1;
}

int gcn_netplay_admit(GcnNetplay* net) {
    if(net->input_playback)return 1;
    if(!net->driver)rnet_session_pump(net->session);
    RNetDriverStatus st=snapshot(net);
    const int error=session_error(net,st);
    if(error)return error;
    int result=net->driver ? rnet_driver_admit(net->driver,st.tick) :
                             rnet_session_try_admit(net->session,st.tick);
    if(result<0) {
        int failure=session_error(net,snapshot(net));
        if(failure)return failure;
    }
    return result;
}

void gcn_netplay_advance(GcnNetplay* net) {
    if(net->driver)rnet_driver_advance(net->driver);
    else if(net->session)rnet_session_advance(net->session);
}

void gcn_netplay_wait(GcnNetplay* net) {
    if(net->driver)SDL_Delay(1);
    else rnet_session_wait_recv(net->session,2);
}

#if defined(GCNLLR_RECOMP_ROLLBACK) || defined(GCNLLR_RECOMP_LOCAL)
bool gcn_netplay_pump(GcnNetplay* net) {
    if(!net->driver)rnet_session_pump(net->session);
    RNetDriverStatus st=snapshot(net);
    const int error=session_error(net,st);
    net->peer_left=error==GCN_NETPLAY_PEER_LEFT;
    return !error && st.running;
}
#endif
