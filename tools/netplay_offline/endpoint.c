/* SPDX-License-Identifier: MIT
 * Windows-only test helper. Link against the same recomp-net as the player.
 * Use its actual buffered bridge, packet decoder and local link notices. */
#include "recomp_net/packet_pipe.h"
#include "recomp_net/config.h"
#include "protocol/rnet_protocol.h"

#define API __declspec(dllexport)
API RNetPacketPipe *endpoint(uintptr_t input,uintptr_t output) {
    return rnet_packet_pipe_open_buffered(input,output,2);
}
API void finish(RNetPacketPipe *p) { rnet_packet_pipe_close(p); }
API int send_packet_to(RNetPacketPipe *p,const rnet_u8 *bytes,int size) {
    return rnet_packet_pipe_send(p,bytes,size);
}
API int lost(RNetPacketPipe *p,int seat) { return rnet_packet_pipe_link_lost(p,seat); }
API int receive_from(RNetPacketPipe *p,rnet_u8 *bytes,unsigned *tip,int seat,unsigned session) {
    int n=rnet_packet_pipe_recv(p,bytes,RNET_PACKET_PIPE_MAX);
    if(n<=0)return n;
    RNetDecodedPacket packet;
    RNetConfig cfg;
    rnet_config_init_defaults(&cfg);
    if(rnet_proto_decode(bytes,n,cfg.protocol_magic,&packet) ||
       packet.session_id!=session ||
       ((packet.type==RNET_PKT_START || packet.type==RNET_PKT_DELAY_SYNC) ?
        seat!=0 : packet.local_slot!=seat))return -2;
    /* Only new sampled input advances this counter. Repeated transmissions
     * and confirmations of previous ticks cannot make a frozen game pass. */
    if(packet.type==RNET_PKT_INPUT)
        for(int i=0;i<packet.frame_count;i++)
            if(packet.frames[i].tick>*tip)*tip=packet.frames[i].tick;
    return n;
}
API unsigned peak(RNetPacketPipe *p,int writing) {
    RNetPacketPipeStats s=rnet_packet_pipe_stats(p);
    return writing?s.peak_out:s.peak_in;
}
/* End a finite workload through a peer departure, not a broken pipe. */
API int leave(RNetPacketPipe *p,int remote,unsigned session) {
    RNetConfig cfg;
    rnet_config_init_defaults(&cfg);
    rnet_u8 bytes[RNET_PACKET_PIPE_MAX];
    int n=rnet_proto_encode_bye(bytes,sizeof(bytes),cfg.protocol_magic,session,remote);
    return n>0?rnet_packet_pipe_send(p,bytes,n):-1;
}
