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

/* The launcher's match pipe, driven from its own thread.
 *
 * Recomp Net's pipe adapter holds 256 datagrams each way and treats a full
 * queue as a terminal failure. A match carries about a thousand datagrams a
 * second, so any stall of the simulation thread longer than a fifth of a
 * second (an area load, a shader compile, a slow disc at boot) closed the
 * transport for good, silently: that side stopped sending and its partner
 * reported the peer gone. This thread empties the adapter continuously into
 * queues sized for seconds of play. The session protocol is datagram-based
 * and recovers lost packets, so a queue that still fills drops its OLDEST
 * datagram, as a socket buffer would, and counts it for the log. Only this
 * thread calls the adapter, which owns one caller thread. */
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <process.h>

#define RELAY_SLOTS 8192u
typedef struct RelayDatagram { rnet_u16 size; rnet_u8 bytes[RNET_PACKET_PIPE_MAX]; } RelayDatagram;
typedef struct RelayQueue { RelayDatagram* rows; unsigned first, count, peak; unsigned long long dropped; } RelayQueue;
struct GcnNetplayRelay {
    RNetPacketPipe* pipe;
    HANDLE thread, wake;
    CRITICAL_SECTION lock;
    RelayQueue incoming, outgoing;
    volatile LONG stop;
    volatile LONG pipe_error; /* RNetPacketPipeError once the adapter fails */
    bool reported;
};

static bool relay_push(RelayQueue* q, const rnet_u8* bytes, size_t size) {
    bool dropped=false;
    if(q->count==RELAY_SLOTS) {
        q->first=(q->first+1)%RELAY_SLOTS;
        --q->count;
        ++q->dropped;
        dropped=true;
    }
    RelayDatagram* row=&q->rows[(q->first+q->count)%RELAY_SLOTS];
    row->size=(rnet_u16)size;
    memcpy(row->bytes,bytes,size);
    if(++q->count>q->peak)q->peak=q->count;
    return !dropped;
}

static int relay_pop(RelayQueue* q, rnet_u8* bytes, size_t capacity) {
    if(!q->count)return 0;
    const RelayDatagram* row=&q->rows[q->first];
    if(row->size>capacity)return -1;
    memcpy(bytes,row->bytes,row->size);
    q->first=(q->first+1)%RELAY_SLOTS;
    --q->count;
    return row->size;
}

static unsigned __stdcall relay_main(void* user) {
    struct GcnNetplayRelay* relay=user;
    rnet_u8 bytes[RNET_PACKET_PIPE_MAX];
    while(!InterlockedCompareExchange(&relay->stop,0,0)) {
        for(;;) {
            int size;
            EnterCriticalSection(&relay->lock);
            size=relay_pop(&relay->outgoing,bytes,sizeof(bytes));
            LeaveCriticalSection(&relay->lock);
            if(size<=0)break;
            if(rnet_packet_pipe_send(relay->pipe,bytes,(size_t)size)!=size)break;
        }
        for(;;) {
            const int size=rnet_packet_pipe_recv(relay->pipe,bytes,sizeof(bytes));
            if(size<=0)break;
            EnterCriticalSection(&relay->lock);
            relay_push(&relay->incoming,bytes,(size_t)size);
            LeaveCriticalSection(&relay->lock);
        }
        const int error=rnet_packet_pipe_error(relay->pipe);
        if(error) {
            InterlockedExchange(&relay->pipe_error,error);
            break;
        }
        WaitForSingleObject(relay->wake,1);
    }
    return 0;
}

static int relay_send(void* ctx, const rnet_u8* bytes, size_t size) {
    struct GcnNetplayRelay* relay=ctx;
    if(InterlockedCompareExchange(&relay->pipe_error,0,0) || !size || size>RNET_PACKET_PIPE_MAX)return -1;
    EnterCriticalSection(&relay->lock);
    relay_push(&relay->outgoing,bytes,size);
    LeaveCriticalSection(&relay->lock);
    SetEvent(relay->wake);
    return (int)size;
}

static int relay_recv(void* ctx, rnet_u8* bytes, size_t capacity) {
    struct GcnNetplayRelay* relay=ctx;
    int size;
    EnterCriticalSection(&relay->lock);
    size=relay_pop(&relay->incoming,bytes,capacity);
    LeaveCriticalSection(&relay->lock);
    if(size)return size;
    return InterlockedCompareExchange(&relay->pipe_error,0,0) ? -1 : 0;
}

static int relay_pump(void* ctx) {
    struct GcnNetplayRelay* relay=ctx;
    return InterlockedCompareExchange(&relay->pipe_error,0,0) ? -1 : 0;
}

static const char* relay_error_name(int error) {
    switch(error) {
    case RNET_PIPE_CLOSED: return "the launcher closed it";
    case RNET_PIPE_IO: return "read/write failure";
    case RNET_PIPE_FRAME: return "malformed data";
    case RNET_PIPE_OVERFLOW: return "queue overflow";
    default: return "unknown failure";
    }
}

static struct GcnNetplayRelay* relay_open(uintptr_t input, uintptr_t output) {
    struct GcnNetplayRelay* relay=calloc(1,sizeof(*relay));
    if(!relay)return NULL;
    relay->incoming.rows=calloc(RELAY_SLOTS,sizeof(RelayDatagram));
    relay->outgoing.rows=calloc(RELAY_SLOTS,sizeof(RelayDatagram));
    relay->wake=CreateEventW(NULL,FALSE,FALSE,NULL);
    if(!relay->incoming.rows || !relay->outgoing.rows || !relay->wake)goto failed;
    relay->pipe=rnet_packet_pipe_open(input,output,2);
    if(!relay->pipe)goto failed;
    InitializeCriticalSection(&relay->lock);
    relay->thread=(HANDLE)_beginthreadex(NULL,0,relay_main,relay,0,NULL);
    if(!relay->thread) {
        DeleteCriticalSection(&relay->lock);
        rnet_packet_pipe_close(relay->pipe);
        goto failed;
    }
    return relay;
failed:
    if(relay->wake)CloseHandle(relay->wake);
    free(relay->incoming.rows);
    free(relay->outgoing.rows);
    free(relay);
    return NULL;
}

static RNetPacketTransport relay_transport(struct GcnNetplayRelay* relay) {
    RNetPacketTransport transport={relay,relay_send,relay_recv,relay_pump,2};
    return transport;
}

/* 1 once the pipe has failed; says why, once. */
static int relay_failed(struct GcnNetplayRelay* relay) {
    const int error=relay ? (int)InterlockedCompareExchange(&relay->pipe_error,0,0) : 0;
    if(error && !relay->reported) {
        relay->reported=true;
        fprintf(stderr,"[netplay] launcher relay failed: %s\n",relay_error_name(error));
    }
    return error!=0;
}

static void relay_close(struct GcnNetplayRelay* relay) {
    if(!relay)return;
    /* Let the session's last datagrams (its bye) reach the pipe first. */
    for(int i=0;i<50;++i) {
        EnterCriticalSection(&relay->lock);
        const unsigned pending=relay->outgoing.count;
        LeaveCriticalSection(&relay->lock);
        if(!pending || InterlockedCompareExchange(&relay->pipe_error,0,0))break;
        SetEvent(relay->wake);
        Sleep(2);
    }
    InterlockedExchange(&relay->stop,1);
    SetEvent(relay->wake);
    WaitForSingleObject(relay->thread,INFINITE);
    CloseHandle(relay->thread);
    fprintf(stderr,"[netplay] launcher relay: longest backlog in=%u out=%u datagrams, dropped in=%llu out=%llu\n",
            relay->incoming.peak,relay->outgoing.peak,relay->incoming.dropped,relay->outgoing.dropped);
    rnet_packet_pipe_close(relay->pipe);
    DeleteCriticalSection(&relay->lock);
    CloseHandle(relay->wake);
    free(relay->incoming.rows);
    free(relay->outgoing.rows);
    free(relay);
}
#else
struct GcnNetplayRelay { int unused; };
static struct GcnNetplayRelay* relay_open(uintptr_t input, uintptr_t output) {
    (void)input; (void)output;
    return NULL;
}
static RNetPacketTransport relay_transport(struct GcnNetplayRelay* relay) {
    RNetPacketTransport transport={relay,NULL,NULL,NULL,2};
    return transport;
}
static int relay_failed(struct GcnNetplayRelay* relay) { (void)relay; return 0; }
static void relay_close(struct GcnNetplayRelay* relay) { (void)relay; }
#endif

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
    if(rnet_session_profiles_begin(net->session,identity ? identity : 1,&caps)) {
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
        net->relay=relay_open((uintptr_t)input,(uintptr_t)output);
        if(!net->relay) {
            fprintf(stderr,"[netplay] could not open the launcher's match pipe\n");
            goto failed;
        }
        const RNetPacketTransport transport=relay_transport(net->relay);
        opened=rnet_session_start_external(net->session,&transport);
        if(!opened)fprintf(stderr,"[netplay] transport=launcher ICE relay\n");
    } else {
        opened=count>2 && slot==0 && !args[5][0]
            ? rnet_session_start_lan_hub(net->session,args[4])
            : rnet_session_start_lan(net->session,args[4],args[5]);
    }
    if(opened) {
        fprintf(stderr,"[netplay] transport initialization failed\n");
        goto failed;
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
    net->input_playback=false;
    if(net->session) {
        rnet_session_send_bye(net->session);
        rnet_session_destroy(net->session);
        net->session=NULL;
    }
    /* After the session: it may send its bye through the pipe. */
    if(net->relay) {
        relay_close(net->relay);
        net->relay=NULL;
    }
}

static int session_error(GcnNetplay* net) {
    RNetSession* session=net->session;
    rnet_u32 tick,local,remote;
    if(relay_failed(net->relay) || rnet_session_transport_failed(session)) {
        fprintf(stderr,"[netplay] the match connection failed\n");
        return -1;
    }
    if(rnet_session_input_desync(session,&tick,&local,&remote)) {
        fprintf(stderr,"[netplay] input disagreement tick=%u local=%08x remote=%08x\n",tick,local,remote);
        return -1;
    }
    if(rnet_session_peer_wire_version_mismatch(session)) {
        fprintf(stderr,"[netplay] incompatible Recomp Net protocol\n");
        return -1;
    }
    // Zero selects explicit BYE packets only. A silent peer still fails.
    if(rnet_session_peer_disconnected(session,0)) {
        fprintf(stderr,"[netplay] peer left the match\n");
        return GCN_NETPLAY_PEER_LEFT;
    }
    if(rnet_session_peer_disconnected(session,15000)) {
        fprintf(stderr,"[netplay] peer disconnected\n");
        return -1;
    }
    return 0;
}

int gcn_netplay_ready(GcnNetplay* net) {
    if(net->input_playback)return 1;
    rnet_session_pump(net->session);
    rnet_u32 profile,transcript;
    const int status=rnet_session_profiles_status(net->session,&profile,&transcript);
    if(status<0)fprintf(stderr,"[netplay] incompatible execution profiles or game build\n");
    if(status<0 || session_error(net))return -1;
    if(!status || !rnet_session_is_running(net->session))return 0;
    fprintf(stderr,"[netplay] startup agreed profile=%u transcript=%08x\n",profile,transcript);
    return 1;
}

int gcn_netplay_admit(GcnNetplay* net) {
    if(net->input_playback)return 1;
    rnet_session_pump(net->session);
    const int error=session_error(net);
    if(error)return error;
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
    return !session_error(net) && rnet_session_is_running(net->session);
}
#endif
