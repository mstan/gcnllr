/* SPDX-License-Identifier: MIT
 * Local runtime processes own independent EXI devices. Each field ends
 * with one exchange, including empty fields. The receiver sees the packet
 * at a reproducible guest boundary, independent of host scheduling. */
static int link_fd(unsigned long long value,bool reading) {
#ifdef _WIN32
    return _open_osfhandle((intptr_t)value,_O_BINARY|(reading?_O_RDONLY:_O_WRONLY));
#else
    (void)reading;
    return (int)value;
#endif
}
/* One runtime per process. Preserve a title's one-shot entry request across
 * checkpoint restore, so returning to the title screen remains possible. */
static u8 link_started;
int gcnllr_link_autostart(int consume) {
    if(link_started || !getenv("GCNLLR_LOCAL_PAIR"))return 0;
    if(consume)link_started=1;
    return 1;
}
static bool link_attach(GcnRecompcoreFirmware* f) {
    link_started=0;
    const char* pair=getenv("GCNLLR_LOCAL_PAIR");
    if(!pair || !*pair)return true;
    const char* count=getenv("GCNLLR_LAN_COUNT");
    f->link_count=count ? (unsigned)atoi(count) : 2;
    if(f->link_count<2 || f->link_count>8)return false;
    unsigned side;
    unsigned long long rd,wr;
    if(sscanf(pair,"%u,%llu,%llu",&side,&rd,&wr)!=3 || side<1 || side>f->link_count || rd==wr)return false;
    gcn_exi_attach_bba(&f->exi,&f->bba,(u8)side);
    f->link_in=link_fd(rd,true);
    f->link_out=link_fd(wr,false);
    if(f->link_in<0 || f->link_out<0)return false;
    fprintf(stderr,"[local-link] GameCube %u connected\n",side);
    return true;
}
static void link_close(GcnRecompcoreFirmware* f) {
    if(!f->bba.endpoint)return;
    fprintf(stderr,"[local-link] GameCube %u sent=%llu received=%llu\n",f->bba.endpoint,
            (unsigned long long)f->tx,(unsigned long long)f->rx);
    for(int i=0;i<2;i++) {
        int fd=i?f->link_out:f->link_in;
        if(fd<0)continue;
#ifdef _WIN32
        _close(fd);
#else
        close(fd);
#endif
    }
}
static bool link_io(int fd,void* data,u32 n,bool writing) {
    u8* bytes=data;
    while(n) {
#ifdef _WIN32
        int got=writing?_write(fd,bytes,n):_read(fd,bytes,n);
#else
        int got=(int)(writing?write(fd,bytes,n):read(fd,bytes,n));
#endif
        if(got<0 && errno==EINTR)continue;
        if(got<=0)return false;
        n-=(u32)got;bytes+=got;
    }
    return true;
}
/* A paused review has no VI ticks. Wake the partner to service its window
 * without admitting a field, modifying the adapter or advancing the game. */
bool gcn_recompcore_link_paused(GcnRecompcoreFirmware* f) {
    if(!f || f->bba.endpoint!=1)return true;
    u32 idle[3]={UINT32_MAX,UINT32_MAX,0};
    return link_io(f->link_out,idle,sizeof idle,true);
}
static bool link_packets(GcnRecompcoreFirmware* f,u64 field,bool sending) {
    GcnBba* b=&f->bba;
    u32 header[3]={(u32)field,(u32)(field>>32),b->queued};
    int fd=sending?f->link_out:f->link_in;
    for(;;) {
        if(!link_io(fd,header,sizeof header,sending))return false;
        if(sending || header[0]!=UINT32_MAX || header[1]!=UINT32_MAX || header[2])break;
        if(f->config.link_idle && !f->config.link_idle(f->config.user))return false;
    }
    if(header[0]!=(u32)field || header[1]!=(u32)(field>>32) || header[2]>sizeof b->outbound) {
        fprintf(stderr,"[local-link] unmatched field %llu vs %u\n",(unsigned long long)field,header[0]);
        return false;
    }
    if(!header[2])return true;
    u8 incoming[sizeof b->outbound];
    u8* buffer=sending?b->outbound:incoming;
    if(!link_io(fd,buffer,header[2],sending))return false;
    for(u32 i=0;i<header[2];) {
        if(header[2]-i<2)return false;
        u32 n=256u*buffer[i]+buffer[i+1];i+=2;
        if(n>header[2]-i || n<14 || n>sizeof b->fifo)return false;
        if(sending)f->tx++;
        else {
            f->rx++;
            gcn_exi_bba_receive(&f->exi,buffer+i,n);
        }
        i+=n;
    }
    if(sending)b->queued=0;
    return true;
}
bool gcn_recompcore_linked(const GcnRecompcoreFirmware* f) {
    return f && f->bba.endpoint;
}
bool gcn_recompcore_link_field(GcnRecompcoreFirmware* f,u64 field) {
    if(!f || !f->bba.endpoint)return true;
    if(f->link_count>2) {
        // The hub drains every sender before delivering the other ports in order.
        if(!link_packets(f,field,true))return false;
        for(unsigned i=1;i<f->link_count;i++)
            if(!link_packets(f,field,false))return false;
        return true;
    }
    const bool first=f->bba.endpoint==1;
    return link_packets(f,field,first) && link_packets(f,field,!first);
}
