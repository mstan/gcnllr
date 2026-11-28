/* SPDX-License-Identifier: MIT */
#include "netplay.h"
#include "recomp_net/startup_profiles.h"
#include <SDL3/SDL_cpuinfo.h>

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

enum { InputRowSeatBytes = 1 + GCN_NETPLAY_ROW_BYTES };
_Static_assert(GCN_NETPLAY_ROW_BYTES <= RNET_INPUT_MAX, "Full input must fit in one sample");

static void sample_local(rnet_u32 tick,RNetInputSample* sample,void* context) {
    GcnNetplay* net=context;
    if(net->sample_host)net->sample_host(net);
    memset(sample,0,sizeof(*sample));
    sample->tick=tick;
    sample->valid=1;
    sample->size=GCN_NETPLAY_ROW_BYTES;
    if(!gcn_netplay_row_pack(sample->bytes,&net->local_pad,net->local_connected,
                           &net->local_mouse,net->local_mouse_enabled))net->input_failed=true;
}

static bool apply_inputs(GcnNetplay* net,const RNetInputSample* slots,int count) {
    net->mouse_slots=net->connected_slots=0;
    for(int i=0;i<count;i++) {
        const RNetInputSample* input=&slots[i];
        GcnllrPad* pad=&net->pads[i];
        *pad=gcn_netplay_neutral_pad();
        net->mouse[i]=(GcnllrKeyboardMouseInput){0};
        // Protocol-neutral priming represents a connected neutral occupied seat.
        bool connected=true,mouse=false;
        if(input->size && (input->size!=GCN_NETPLAY_ROW_BYTES ||
           !gcn_netplay_row_unpack(input->bytes,pad,&connected,&net->mouse[i],&mouse)))return false;
        if(connected)net->connected_slots|=(unsigned char)(1u<<i);
        if(mouse)net->mouse_slots|=(unsigned char)(1u<<i);
    }
    return true;
}

void gcn_netplay_record_rows(GcnNetplay* net,const RNetInputSample* slots,int count) {
    if(net->input_recording) {
        rnet_u8 row[4 * InputRowSeatBytes]={0};
        for(int seat=0;seat<count;seat++) {
            const RNetInputSample* sample=&slots[seat];
            rnet_u8* output=&row[seat * InputRowSeatBytes];
            if(sample->size==0 || sample->size==GCN_NETPLAY_ROW_BYTES) {
                output[0]=sample->size;
                memcpy(output+1,sample->bytes,sample->size);
            }
        }
        if(fwrite(row,InputRowSeatBytes,(size_t)count,net->input_recording)!=(size_t)count) {
            fprintf(stderr,"[netplay] input recording write failed\n");
            fclose(net->input_recording);
            net->input_recording=NULL;
        }
    }
}
bool gcn_netplay_publish(GcnNetplay* net,rnet_u32 tick,const RNetInputSample* slots,int count,bool replay) {
    (void)tick;
    if(count<0 || count>4 || !apply_inputs(net,slots,count)) {net->input_failed=true;return false;}
    if(!replay && net->mode!=RNET_SYNC_LOCAL_V4)gcn_netplay_record_rows(net,slots,count);
    return true;
}
static void publish(rnet_u32 tick,const RNetInputSample* slots,int count,void* context) {
    (void)gcn_netplay_publish(context,tick,slots,count,false);
}

static int playback_admit(GcnNetplay* net) {
    rnet_u8 row[4 * InputRowSeatBytes];
    const size_t size=net->count * InputRowSeatBytes;
    const size_t got=fread(row,1,size,net->input_playback);
    if(!got && feof(net->input_playback) && !ferror(net->input_playback)) {
        fprintf(stderr,"[netplay] input playback reached the end of the recording\n");
        return 2;
    }
    if(got!=size) {
        fprintf(stderr,"[netplay] input playback row is unreadable or truncated\n");
        return -1;
    }
    RNetInputSample samples[4]={0};
    for(unsigned seat=0;seat<net->count;seat++) {
        const rnet_u8* input=&row[seat * InputRowSeatBytes];
        const unsigned bytes=input[0];
        if(bytes!=0 && bytes!=GCN_NETPLAY_ROW_BYTES) {
            fprintf(stderr,"[netplay] input playback has an invalid seat sample\n");
            return -1;
        }
        samples[seat].size=(rnet_u8)bytes;
        memcpy(samples[seat].bytes,input+1,bytes);
    }
    return apply_inputs(net,samples,net->count) ? 1:-1;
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

bool gcn_netplay_open(GcnNetplay* net,const char* const args[7],RNetSyncMode mode,bool blank_card,
                      const char* record_path,const char* playback_path,const GcnNetplayPipeConfig* pipe) {
    const size_t count=strlen(args[3]);
    const size_t identity_length=strlen(args[6]);
    char wire_identity[9]={0};
    if(identity_length!=64 ||
       strspn(args[6],"0123456789abcdefABCDEF")!=identity_length)return false;
    rnet_u8 full_identity[32];
    for(size_t i=0;i<32;++i) {
        const unsigned char a=(unsigned char)args[6][i*2];
        const unsigned char b=(unsigned char)args[6][i*2+1];
        const unsigned high=a>='a'?a-'a'+10u:a>='A'?a-'A'+10u:a-'0';
        const unsigned low=b>='a'?b-'a'+10u:b>='A'?b-'A'+10u:b-'0';
        full_identity[i]=(rnet_u8)((high<<4)|low);
    }
    memcpy(wire_identity,args[6],identity_length<8 ? identity_length : 8);
    rnet_u32 id,slot,delay,identity;
    if(count<2 || count>4 || !parse_u32(args[0],10,&id) || !id ||
       !parse_u32(args[1],10,&slot) || slot>=count ||
       !parse_u32(args[2],10,&delay) || delay<(mode==RNET_SYNC_LOCAL_V4 ? 0u:2u) || delay>20 ||
       !parse_u32(wire_identity,16,&identity) ||
       (!playback_path && !args[4][0]) || (record_path && playback_path) ||
       ((record_path || playback_path) && identity_length!=64) || (pipe && playback_path))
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
    net->mode=mode;
    net->recording_path=record_path;
    memcpy(net->compatibility_sha256,args[6],64);
    net->compatibility_sha256[64]=0;
    net->count=(unsigned char)count;
    net->local_slot=(unsigned char)slot;
    // Each row stores the resolved seat samples at one game input boundary.
    // Local perspective and transport addresses are independent of the input stream.
    unsigned char header[80]="GCNRPL02";
    memcpy(header+8,args[6],identity_length);
    header[72]=net->count;
    header[73]=blank_card;
    memcpy(header+74,net->ports,count);
    header[78]=GCN_NETPLAY_ROW_VERSION;header[79]=(unsigned char)mode;
    if(playback_path) {
        unsigned char actual[sizeof(header)];
        net->input_playback=fopen(playback_path,"rb");
        if(!net->input_playback ||
           fread(actual,1,sizeof(actual),net->input_playback)!=sizeof(actual) ||
           memcmp(header,actual,sizeof(header))) {
            fprintf(stderr,"[netplay] input playback does not match this build, disc or seat configuration\n");
            goto failed;
        }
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
    identity=(identity^GCN_NETPLAY_ROW_VERSION)*16777619u;
    if(rnet_experiment_profiles_begin_full(net->session,identity ? identity : 1,&caps,mode,full_identity)) {
        fprintf(stderr,"[netplay] simulation profile registration failed\n");
        goto failed;
    }
    int opened;
    if(pipe) {
        net->packet_pipe=rnet_packet_pipe_open(pipe->input,pipe->output,pipe->path);
        if(!net->packet_pipe)goto failed;
        const RNetPacketTransport transport=rnet_packet_pipe_transport(net->packet_pipe);
        opened=rnet_session_start_external(net->session,&transport);
    } else {
        opened=count>2 && slot==0 && !args[5][0]
            ? rnet_session_start_lan_hub(net->session,args[4])
            : rnet_session_start_lan(net->session,args[4],args[5]);
    }
    if(opened) {
        fprintf(stderr,"[netplay] packet transport initialization failed\n");
        goto failed;
    }
    if(record_path) {
        net->input_recording=fopen(record_path,"wbx");
        if(net->input_recording &&
           fwrite(header,1,sizeof(header),net->input_recording)!=sizeof(header)) {
            fclose(net->input_recording);
            net->input_recording=NULL;
        }
        if(!net->input_recording)fprintf(stderr,"[netplay] could not start input recording\n");
    }
    fprintf(stderr,"[netplay] seat=%u port=%u players=%u input-delay=%u\n",
            net->local_slot+1,net->ports[slot]+1,net->count,config.input_delay);
    if(blank_card)fprintf(stderr,"[netplay] Slot A: formatted volatile 251-block card\n");
    return true;
failed:
    gcn_netplay_close(net);
    return false;
}

void gcn_netplay_report_metadata(const GcnNetplay* net,FILE* file) {
    RNetSessionStats stats={0};
    rnet_session_get_stats(net->session,&stats);
    rnet_u32 profile=0,transcript=0;
    const int agreed=rnet_session_profiles_status(net->session,&profile,&transcript);
    // Path labels originate in the transport, but keep JSON independent of
    // arbitrary strings and never include peer addresses or credentials.
    const char* path="unknown";
    const char* const paths[]={"host","srflx","prflx","relay","direct","hub","lan","pending","failed","unknown"};
    for(size_t i=0;i<sizeof(paths)/sizeof(*paths);++i)
        if(!strcmp(stats.ice_path,paths[i])) {path=paths[i];break;}
    fprintf(file,"\"session\":{\"mode\":\"%s\",\"compatibility_sha256\":\"%s\","
        "\"row_version\":%u,\"row_bytes\":%u,\"profile_agreed\":%s,\"profile\":%u,"
        "\"profile_transcript\":%u,\"seats\":%u,\"local_seat\":%u,\"path\":\"%s\","
        "\"sim_tick\":%u,\"delay_ticks\":%u,\"input_desync\":%s,\"peer_gone\":%s,"
        "\"transport_failed\":%s,\"stall_streaks\":%u,\"max_admit_wait_ms\":%u,"
        "\"packets_rx\":%u,\"input_bundle_sends\":%u,\"peers\":[",
        net->mode==RNET_SYNC_LOCAL_V4?"local":"delay",net->compatibility_sha256,
        GCN_NETPLAY_ROW_VERSION,GCN_NETPLAY_ROW_BYTES,agreed>0?"true":"false",profile,
        transcript,net->count,net->local_slot,path,stats.sim_tick,stats.delay,
        stats.input_desync?"true":"false",stats.peer_gone?"true":"false",
        rnet_session_transport_failed(net->session)?"true":"false",stats.stall_streaks,
        stats.max_admit_wait_ms,stats.packets_rx,stats.input_bundle_sends);
    for(unsigned seat=0;seat<net->count;++seat) {
        RNetPeerTelemetry peer={0};
        const int valid=rnet_session_get_peer_telemetry(net->session,(int)seat,&peer);
        fprintf(file,"%s{\"seat\":%u,\"network_valid\":%s,\"path\":%u,\"rtt_us\":%u,"
            "\"jitter_us\":%u,\"sent\":%u,\"received\":%u,\"lost\":%u}",seat?",":"",seat,
            valid?"true":"false",peer.path,peer.rtt_us,peer.jitter_us,peer.sent,peer.received,peer.lost);
    }
    fputs("]},",file);
}

static void report_without_local_driver(const GcnNetplay* net) {
    if(!net->session || !net->recording_path)return;
    const size_t size=strlen(net->recording_path)+32;
    char* path=malloc(size);
    if(!path)return;
    snprintf(path,size,"%s.match.json",net->recording_path);
    // A Local driver writes its fuller report first. Never replace it.
    FILE* file=fopen(path,"wbx");
    free(path);
    if(!file)return;
    fputc('{',file);
    gcn_netplay_report_metadata(net,file);
    fputs("\"driver\":null,\"confirmed_state_validation\":false,\"measured_input_latency_us\":null}\n",file);
    if(fclose(file))fprintf(stderr,"[netplay] match report flush failed\n");
}

void gcn_netplay_close(GcnNetplay* net) {
    report_without_local_driver(net);
    if(net->input_recording) {
        if(fclose(net->input_recording))fprintf(stderr,"[netplay] input recording flush failed\n");
        net->input_recording=NULL;
    }
    if(net->input_playback) {
        fclose(net->input_playback);
        net->input_playback=NULL;
    }
    if(net->session) {
        rnet_session_send_bye(net->session);
        rnet_session_destroy(net->session);
        net->session=NULL;
    }
    rnet_packet_pipe_close(net->packet_pipe);net->packet_pipe=NULL;
}

static bool failed(GcnNetplay* net) {
    RNetSession* session=net->session;
    if(net->input_failed || rnet_session_transport_failed(session)) {
        fprintf(stderr,"[netplay] invalid canonical input or packet transport failure\n");
        return true;
    }
    rnet_u32 tick,local,remote;
    if(rnet_session_input_desync(session,&tick,&local,&remote)) {
        fprintf(stderr,"[netplay] input disagreement tick=%u local=%08x remote=%08x\n",tick,local,remote);
        return true;
    }
    if(rnet_session_peer_wire_version_mismatch(session)) {
        fprintf(stderr,"[netplay] incompatible Recomp Net protocol\n");
        return true;
    }
    if(rnet_session_peer_disconnected(session,15000)) {
        fprintf(stderr,"[netplay] peer disconnected\n");
        return true;
    }
    return false;
}

int gcn_netplay_ready(GcnNetplay* net) {
    if(net->input_playback)return 1;
    rnet_session_pump(net->session);
    rnet_u32 profile,transcript;
    const int status=rnet_session_profiles_status(net->session,&profile,&transcript);
    if(status<0)fprintf(stderr,"[netplay] incompatible execution profiles or game build\n");
    if(status<0 || failed(net))return -1;
    if(!status || !rnet_session_is_running(net->session))return 0;
    fprintf(stderr,"[netplay] startup agreed profile=%u transcript=%08x\n",profile,transcript);
    return 1;
}

int gcn_netplay_admit(GcnNetplay* net) {
    if(net->input_playback)return playback_admit(net);
    rnet_session_pump(net->session);
    if(failed(net))return -1;
    return rnet_session_try_admit(net->session,rnet_session_sim_tick(net->session));
}

void gcn_netplay_advance(GcnNetplay* net) {
    if(net->session)rnet_session_advance(net->session);
}

void gcn_netplay_wait(GcnNetplay* net) {
    rnet_session_wait_recv(net->session,2);
}

bool gcn_netplay_pump(GcnNetplay* net) {
    rnet_session_pump(net->session);
    return !failed(net) && rnet_session_is_running(net->session);
}
