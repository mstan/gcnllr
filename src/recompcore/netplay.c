/* SPDX-License-Identifier: MIT */
#include "netplay.h"
#include "recomp_net/startup_profiles.h"
#include <SDL3/SDL_cpuinfo.h>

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

static void sample_local(rnet_u32 tick,RNetInputSample* sample,void* context) {
    const GcnNetplay* net=context;
    const GcnllrPad* pad=&net->local_pad;
    sample->tick=tick;
    sample->valid=1;
    sample->size=8;
    sample->bytes[0]=(rnet_u8)(pad->buttons>>8);
    sample->bytes[1]=(rnet_u8)pad->buttons;
    sample->bytes[2]=(rnet_u8)pad->stick_x;
    sample->bytes[3]=(rnet_u8)pad->stick_y;
    sample->bytes[4]=(rnet_u8)pad->substick_x;
    sample->bytes[5]=(rnet_u8)pad->substick_y;
    sample->bytes[6]=pad->trigger_l;
    sample->bytes[7]=pad->trigger_r;
}

static void publish(rnet_u32 tick,const RNetInputSample* slots,int count,void* context) {
    (void)tick;
    GcnNetplay* net=context;
    for(int i=0;i<count;i++) {
        const RNetInputSample* input=&slots[i];
        GcnllrPad* pad=&net->pads[i];
        *pad=(GcnllrPad){0};
        if(input->size!=8)continue;
        const rnet_u8* bytes=input->bytes;
        pad->buttons=(rnet_u32)bytes[0]<<8 | bytes[1];
        pad->stick_x=(int8_t)bytes[2];pad->stick_y=(int8_t)bytes[3];
        pad->substick_x=(int8_t)bytes[4];pad->substick_y=(int8_t)bytes[5];
        pad->trigger_l=bytes[6];pad->trigger_r=bytes[7];
    }
}

static RNetProfileCaps execution_capabilities(void) {
    RNetProfileCaps caps={.backends=1,.profiles=1}; /* qualified function-native CPU */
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

bool gcn_netplay_open(GcnNetplay* net,const char* const args[7]) {
    const size_t count=strlen(args[3]);
    rnet_u32 id,slot,delay,identity;
    if(count<2 || count>4 || !parse_u32(args[0],10,&id) || !id ||
       !parse_u32(args[1],10,&slot) || slot>=count ||
       !parse_u32(args[2],10,&delay) || delay<2 || delay>20 ||
       !parse_u32(args[6],16,&identity) || !identity || !args[4][0])
        return false;
    unsigned used=0;
    for(size_t i=0;i<count;i++) {
        const unsigned port=(unsigned)(args[3][i]-'0');
        if(port>=4 || (used&(1u<<port)))return false;
        net->ports[i]=(unsigned char)port;
        used|=1u<<port;
        identity=(identity^port)*16777619u;
    }
    net->count=(unsigned char)count;
    net->local_slot=(unsigned char)slot;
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
    if(rnet_session_profiles_begin(net->session,identity ? identity : 1,&caps))goto failed;
    const int opened=count>2 && slot==0 && !args[5][0]
        ? rnet_session_start_lan_hub(net->session,args[4])
        : rnet_session_start_lan(net->session,args[4],args[5]);
    if(opened)goto failed;
    fprintf(stderr,"[netplay] seat=%u port=%u players=%u input-delay=%u\n",
            net->local_slot+1,net->ports[slot]+1,net->count,config.input_delay);
    return true;
failed:
    gcn_netplay_close(net);
    return false;
}

void gcn_netplay_close(GcnNetplay* net) {
    if(!net->session)return;
    rnet_session_send_bye(net->session);
    rnet_session_destroy(net->session);
    net->session=NULL;
}

static bool failed(GcnNetplay* net) {
    RNetSession* session=net->session;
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
    rnet_session_pump(net->session);
    if(failed(net))return -1;
    return rnet_session_try_admit(net->session,rnet_session_sim_tick(net->session));
}

void gcn_netplay_advance(GcnNetplay* net) {
    rnet_session_advance(net->session);
}

void gcn_netplay_wait(GcnNetplay* net) {
    rnet_session_wait_recv(net->session,2);
}
