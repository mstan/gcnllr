/* SPDX-License-Identifier: GPL-3.0-or-later
 * ABI8 device adapter. Vertex sizing and raster arithmetic come from the
 * pinned maintained software floor; no guest CPU executor is linked here.
 */
#define GCNLLR_SOFTWARE_GX_BUILD 1
#include "provider.h"
#include "device.h"
#include "gx/gx_raster.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CARRY_CAP (256u*1024u)
static struct {
    GcnllrNativeGxConfig config;
    GcnllrNativeGxStatus status;
    CPUState memory;
    GxCpState cp;
    u32 bp[256],xf[0x1058];
    u8 tmem[1024u*1024u],carry[CARRY_CAP];
    u32 used,current_dl,dl_depth;
    u64 frames,publications;
    u8* scanout;
    u32 scanout_width,scanout_height;
    int active,busy;
} s;
static const GcnllrDisplayApi* display;
static int display_started;
#include "vertex.inc"

void swgx_fail(const char* why) {
    if(!s.status.failed)fprintf(stderr,"[software-gx] failed: %s\n",why);
    s.status.failed=1;
}
int swgx_failed(void) {return s.status.failed!=0;}
int swgx_write(u32 address,const u8* data,u32 size,u32 flags,u32 width,u32 height,u32 stride) {
    if(swgx_failed())return 0;
    if(address>s.memory.ram_size || size>s.memory.ram_size-address ||
       !s.config.write_copy(s.config.user,address,data,size,flags,width,height,stride)) {
        swgx_fail("Machine rejected software copy");return 0;
    }
    return 1;
}
const u8* gcn_gx_tmem(void) {return s.tmem;}
u64 gcn_gx_frame_count(void) {return s.frames;}
u64 gcn_gx_xfb_pub_count(void) {return s.publications;}
u32 gcn_gx_current_dl(void) {return s.current_dl;}
void gcn_gx_state_audit_dump(void) {}
void gcn_gx_xfb_write_begin(void) {}
void gcn_gx_xfb_write_end(void) {}
void gcn_gx_xfb_hash_feed(const u8* p,u32 a,u32 b,u32 c) {(void)p;(void)a;(void)b;(void)c;}
void gcn_gx_xfb_dump_feed(const u8* p,u32 a,u32 b,u32 c) {(void)p;(void)a;(void)b;(void)c;}
void gcn_gx_xfb_hash_publish_done(void) {}

static void cp_write(u8 reg,u32 value) {
    switch(reg&0xf0u) {
    case 0x30:s.cp.matrix_index_a=value;break;
    case 0x40:s.cp.matrix_index_b=value;break;
    case 0x50:s.cp.vtx_desc_lo=value;break;
    case 0x60:s.cp.vtx_desc_hi=value;break;
    case 0x70:s.cp.vat_g0[reg&7u]=value;break;
    case 0x80:s.cp.vat_g1[reg&7u]=value;break;
    case 0x90:s.cp.vat_g2[reg&7u]=value;break;
    case 0xa0:s.cp.array_bases[reg&15u]=value&0x1fffffffu;break;
    case 0xb0:s.cp.array_strides[reg&15u]=value&255u;break;
    default:break; /* Performance-query state has no rendering input. */
    }
}
static void xf_write(u32 address,u32 count,const u8* bytes) {
    if(address>=0x1058u || count>0x1058u-address) {swgx_fail("XF range");return;}
    for(u32 i=0;i<count;i++) {
        s.xf[address+i]=rd32(bytes+i*4u);
        gx_raster_record_xf_write(address+i,s.xf[address+i],0,s.current_dl);
    }
}
static void bp_write(u8 reg,u32 value) {
    const u32 mask=s.bp[0xfe]&0xffffffu;
    value=((s.bp[reg]&~mask)|(value&mask))&0xffffffu;
    if(reg!=0xfe)s.bp[0xfe]=0xffffffu;
    if(s.bp[reg]!=value)gx_raster_notify_bp_write(reg);
    s.bp[reg]=value;
    gx_raster_record_bp_write(reg,value,0,s.current_dl);
    if(reg==0x52) {
        gx_raster_efb_copy(&s.cp);
        if(!swgx_failed()) {
            if(value&(1u<<14)){s.status.display_copies++;s.publications++;}
            else s.status.texture_copies++;
        }
    } else if(reg==0x65) {
        u32 src=(s.bp[0x64]<<5)&0x1ffffffu,dest=(value&0x3ffu)<<9;
        u32 count=((value>>10)&0x7ffu)*32u;
        if(src>s.memory.ram_size || count>s.memory.ram_size-src || count>sizeof(s.tmem)-dest)
            swgx_fail("TLUT range");
        else memcpy(s.tmem+dest,s.memory.ram+src,count);
    } else if(reg==0x45 || reg==0x47 || reg==0x48) {
        if(reg==0x45 && (value&255u)!=2u) {swgx_fail("Unsupported DrawDone value");return;}
        if(reg==0x45)s.frames++;
        if(s.config.bp_write && !swgx_failed())s.config.bp_write(s.config.user,reg,value);
    }
}
static u32 run(const u8*,u32);
static u32 command(const u8* p,u32 size) {
    if(!size || swgx_failed())return 0;
    const u8 op=p[0];
    if(op==0 || op==0x44 || op==0x48)return 1;
    if(op==8) {if(size<6)return 0;cp_write(p[1],rd32(p+2));return 6;}
    if(op==0x10) {
        if(size<5)return 0;
        u32 value=rd32(p+1),count=(value>>16)+1u,total=5u+count*4u;
        if(size<total)return 0;
        xf_write(value&0xffffu,count,p+5);return total;
    }
    if(op==0x20 || op==0x28 || op==0x30 || op==0x38) {
        if(size<5)return 0;
        u32 value=rd32(p+1),array=op/8u+8u,count=((value>>12)&15u)+1u;
        u64 address=(u64)s.cp.array_bases[array]+(u64)(value>>16)*s.cp.array_strides[array];
        if(address>s.memory.ram_size || count*4u>s.memory.ram_size-address)swgx_fail("Indexed XF range");
        else xf_write(value&0xfffu,count,s.memory.ram+(u32)address);
        return 5;
    }
    if(op==0x61) {if(size<5)return 0;u32 value=rd32(p+1);bp_write((u8)(value>>24),value);return 5;}
    if(op==0x40) {
        if(size<9)return 0;
        u32 address=rd32(p+1)&0x1fffffffu,length=rd32(p+5);
        if(s.dl_depth>=16 || address>s.memory.ram_size || length>s.memory.ram_size-address) {
            swgx_fail("Display list recursion/range");return 9;
        }
        u32 previous=s.current_dl;s.current_dl=address;s.dl_depth++;
        u32 consumed=run(s.memory.ram+address,length);
        s.dl_depth--;s.current_dl=previous;
        if(consumed!=length)swgx_fail("Incomplete display list");
        return 9;
    }
    if(op>=0x80 && op<=0xbf) {
        if(size<3)return 0;
        u32 count=rd16(p+1),stride=gx_vertex_size(&s.cp,op&7u);
        if(!stride || count>(CARRY_CAP-3u)/stride) {swgx_fail("Unsized/oversized primitive");return 0;}
        u32 total=3u+count*stride;
        if(size<total)return 0;
        gx_raster_draw(&s.cp,(op>>3)&7u,op&7u,p+3,count,stride);
        if(!swgx_failed())s.status.draws++;
        return total;
    }
    swgx_fail("Unknown FIFO opcode");return 0;
}
static u32 run(const u8* data,u32 size) {
    u32 used=0;
    while(used<size && !swgx_failed()) {u32 n=command(data+used,size-used);if(!n)break;used+=n;}
    return used;
}
static int enter(void) {
    if(!s.active || swgx_failed())return 0;
    if(s.busy) {swgx_fail("Reentrant software GX entry");return 0;}
    s.busy=1;return 1;
}
static int fifo(const u8* bytes,u32 size) {
    if(!enter())return 0;
    if(!bytes && size)swgx_fail("Null FIFO input");
    u32 offset=0;
    while(offset<size && !swgx_failed()) {
        u32 n=size-offset;if(n>CARRY_CAP-s.used)n=CARRY_CAP-s.used;
        if(!n) {swgx_fail("FIFO carry capacity");break;}
        memcpy(s.carry+s.used,bytes+offset,n);s.used+=n;offset+=n;
        u32 consumed=run(s.carry,s.used);
        if(consumed){memmove(s.carry,s.carry+consumed,s.used-consumed);s.used-=consumed;}
    }
    s.status.fifo_bytes+=offset;s.busy=0;return !swgx_failed();
}
static int drain(void) {if(!enter())return 0;s.busy=0;return 1;}
static void status(GcnllrNativeGxStatus* out) {
    if(!out)return;
    if(display_started) {
        GcnllrDisplayStatus d={0};display->status(&d);
        s.status.pad=d.pad;s.status.quit=d.quit;
        if(d.failed)swgx_fail("Presenter failed");
    }
    *out=s.status;
}
static u8 channel(int x) {return (u8)(x<0 ? 0:x>255 ? 255:x);}
static int peek(u32 depth,u16 x,u16 y,u32* value) {
    if(!value || !enter())return 0;
    int ok=1;
    if(depth==2) {
        if(!s.scanout || x>=s.scanout_width || y>=s.scanout_height)ok=0;
        else {
            const u8* p=s.scanout+((size_t)y*s.scanout_width+(x&~1u))*2;
            int c=p[(x&1u)*2]-16,d=p[1]-128,e=p[3]-128;
            *value=0xff000000u|((u32)channel((298*c+409*e+128)>>8)<<16)|
                ((u32)channel((298*c-100*d-208*e+128)>>8)<<8)|channel((298*c+516*d+128)>>8);
        }
    } else if(depth>1 || x>=640 || y>=528)ok=0;
    else *value=depth ? swgx_depth(x,y):swgx_color(x,y);
    s.busy=0;return ok && !swgx_failed();
}
static int present(const u8* data,u32 width,u32 height,u32 stride) {
    if(!enter())return 0;
    if(!data || !width || width>1024 || (width&1u) || !height || height>1024 || stride<width*2u ||
       (u64)(height-1u)*stride+(u64)width*2u>SIZE_MAX)
        swgx_fail("Scanout layout");
    else {
        u8* copy=(u8*)malloc((size_t)width*height*2u);
        if(!copy)swgx_fail("Scanout allocation");
        else {
            for(u32 y=0;y<height;y++)memcpy(copy+(size_t)y*width*2u,data+(size_t)y*stride,width*2u);
            if(display_started && !display->publish(data,width,height,stride))swgx_fail("Presenter rejected scanout");
            if(!swgx_failed()) {free(s.scanout);s.scanout=copy;copy=NULL;s.scanout_width=width;s.scanout_height=height;s.status.presents++;}
            free(copy);
        }
    }
    s.busy=0;return !swgx_failed();
}
static void stop(void) {
    if(s.busy) {swgx_fail("Reentrant software GX stop");return;}
    if(display_started){display->stop();display_started=0;}
    free(s.scanout);s.scanout=NULL;s.active=0;
}
static int start(const GcnllrNativeGxConfig* config) {
    if(!config || config->abi!=GCNLLR_NATIVE_GX_ABI || s.active || !config->mem1 ||
       !config->mem1_size || !config->write_copy || config->own_copy || config->pending_read ||
       config->prepare_read || (!config->hidden && !display))return 0;
    memset(&s,0,sizeof(s));s.config=*config;s.memory.ram=config->mem1;s.memory.ram_size=config->mem1_size;
    s.bp[0xfe]=0xffffffu;s.status.pad.stick_x=s.status.pad.stick_y=128;
    s.status.pad.substick_x=s.status.pad.substick_y=128;
    gx_raster_init(&s.memory,s.bp,s.xf);gx_raster_restore_reset();
    if(display) {
        GcnllrDisplayConfig d={GCNLLR_DISPLAY_ABI,config->title,config->data_directory,config->cache_directory,config->hidden};
        if(!display->start(&d)) {swgx_fail("Presenter start");return 0;}
        display_started=1;
    }
    s.active=1;return 1;
}
static const GcnllrNativeGxApi api={GCNLLR_NATIVE_GX_ABI,start,fifo,drain,status,peek,stop,present,drain,0,NULL,NULL,NULL};
SWGX_API const GcnllrNativeGxApi* gcnllr_native_gx_get_api(u32 abi) {return abi==GCNLLR_NATIVE_GX_ABI ? &api:NULL;}
SWGX_API int gcnllr_software_gx_bind_display_v1(const GcnllrDisplayApi* value) {
    if(s.active || (value && (value->abi!=GCNLLR_DISPLAY_ABI || !value->start || !value->publish || !value->status || !value->stop)))return 0;
    display=value;return 1;
}
SWGX_API const char* gcnllr_software_gx_identity_v1(void) {return "software-gx-abi10-serial-eager-v1";}
