/* SPDX-License-Identifier: MIT */
#include "netplay.h"
#include <gc_wii/exclusive_file.h>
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

enum { PadBytes = 8, MouseBytes = 22, InputRowSeatBytes = 1 + MouseBytes };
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
    const GcnNetplay* net=context;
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

static void publish(rnet_u32 tick,const RNetInputSample* slots,int count,void* context) {
    (void)tick;
    GcnNetplay* net=context;
    if(net->input_recording) {
        rnet_u8 row[4 * InputRowSeatBytes]={0};
        for(int seat=0;seat<count;seat++) {
            const RNetInputSample* sample=&slots[seat];
            rnet_u8* output=&row[seat * InputRowSeatBytes];
            if(sample->size==PadBytes || sample->size==MouseBytes) {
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
    apply_inputs(net,slots,count);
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
        if(bytes!=0 && bytes!=PadBytes && bytes!=MouseBytes) {
            fprintf(stderr,"[netplay] input playback has an invalid seat sample\n");
            return -1;
        }
        samples[seat].size=(rnet_u8)bytes;
        memcpy(samples[seat].bytes,input+1,bytes);
    }
    apply_inputs(net,samples,net->count);
    return 1;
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

bool gcn_netplay_open(GcnNetplay* net,const char* const args[7],bool blank_card,
                      const char* record_path,const char* playback_path) {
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
       (!playback_path && !args[4][0]) || (record_path && playback_path) ||
       ((record_path || playback_path) && identity_length!=64))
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
    // Each row stores the resolved seat samples at one game input boundary.
    // Local perspective and transport addresses are independent of the input stream.
    unsigned char header[80]="GCNRPL01";
    memcpy(header+8,args[6],identity_length);
    header[72]=net->count;
    header[73]=blank_card;
    memcpy(header+74,net->ports,count);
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
    if(rnet_session_profiles_begin(net->session,identity ? identity : 1,&caps)) {
        fprintf(stderr,"[netplay] simulation profile registration failed\n");
        goto failed;
    }
    const int opened=count>2 && slot==0 && !args[5][0]
        ? rnet_session_start_lan_hub(net->session,args[4])
        : rnet_session_start_lan(net->session,args[4],args[5]);
    if(opened) {
        fprintf(stderr,"[netplay] LAN transport initialization failed\n");
        goto failed;
    }
    if(record_path) {
        net->input_recording=gc_wii_fopen_new(record_path,1);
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

void gcn_netplay_close(GcnNetplay* net) {
    if(net->input_recording) {
        if(fclose(net->input_recording))fprintf(stderr,"[netplay] input recording flush failed\n");
        net->input_recording=NULL;
    }
    if(net->input_playback) {
        fclose(net->input_playback);
        net->input_playback=NULL;
    }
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

#ifdef GCNLLR_RECOMP_ROLLBACK
bool gcn_netplay_pump(GcnNetplay* net) {
    rnet_session_pump(net->session);
    return !failed(net) && rnet_session_is_running(net->session);
}
#endif
