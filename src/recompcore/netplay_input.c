/* SPDX-License-Identifier: MIT */
#include "gcnllr/netplay_input.h"
#include <math.h>
#include <string.h>

static GcnllrPad neutral(void) {
    return (GcnllrPad){.stick_x=128,.stick_y=128,.substick_x=128,.substick_y=128};
}
static void put_float(uint8_t* p,float f) {
    uint32_t bits;
    if(!isfinite(f) || f==0.f)f=0.f;
    memcpy(&bits,&f,4);
    for(unsigned i=0;i<4;++i)p[i]=(uint8_t)(bits>>(24-i*8));
}
static float get_float(const uint8_t* p) {
    uint32_t bits=(uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];
    float f;memcpy(&f,&bits,4);return f;
}
bool gcn_netplay_row_pack(uint8_t row[GCN_NETPLAY_ROW_BYTES],const GcnllrPad* pad,
    bool connected,const GcnllrKeyboardMouseInput* mouse,bool enabled) {
    if(!row || (connected && !pad) || (connected && enabled && !mouse))return false;
    GcnllrPad idle=neutral();
    if(!connected) {pad=&idle;enabled=false;}
    if(pad->buttons&~0xffffu)return false;
    memset(row,0,GCN_NETPLAY_ROW_BYTES);
    row[0]=GCN_NETPLAY_ROW_VERSION;row[1]=(uint8_t)(connected|(enabled<<1));
    row[2]=(uint8_t)(pad->buttons>>8);row[3]=(uint8_t)pad->buttons;
    row[4]=(uint8_t)pad->stick_x;row[5]=(uint8_t)pad->stick_y;
    row[6]=(uint8_t)pad->substick_x;row[7]=(uint8_t)pad->substick_y;
    row[8]=pad->trigger_l;row[9]=pad->trigger_r;
    if(enabled) {
        put_float(row+12,mouse->yaw);put_float(row+16,mouse->pitch);
        float strafe=isfinite(mouse->strafe) ? mouse->strafe:0.f;
        put_float(row+20,fmaxf(-1.f,fminf(1.f,strafe)));
        row[24]=(uint8_t)(mouse->visor_step<0 ? -1:mouse->visor_step>0 ? 1:0);
        row[25]=(uint8_t)(mouse->lock_on!=0);
    }
    return true;
}
bool gcn_netplay_row_unpack(const uint8_t row[GCN_NETPLAY_ROW_BYTES],GcnllrPad* pad,
    bool* connected,GcnllrKeyboardMouseInput* mouse,bool* enabled) {
    if(!row || !pad || !connected || !mouse || !enabled ||
       row[0]!=GCN_NETPLAY_ROW_VERSION || (row[1]&~3u))return false;
    GcnllrPad p={.buttons=(uint32_t)row[2]<<8|row[3],
        .stick_x=row[4],.stick_y=row[5],.substick_x=row[6],.substick_y=row[7],
        .trigger_l=row[8],.trigger_r=row[9]};
    GcnllrKeyboardMouseInput m={.yaw=get_float(row+12),.pitch=get_float(row+16),
        .strafe=get_float(row+20),.visor_step=(int8_t)row[24],.lock_on=row[25]};
    uint8_t canonical[GCN_NETPLAY_ROW_BYTES];
    if(!gcn_netplay_row_pack(canonical,&p,(row[1]&1)!=0,&m,(row[1]&2)!=0) ||
       memcmp(canonical,row,GCN_NETPLAY_ROW_BYTES))return false;
    *pad=p;*mouse=m;*connected=(row[1]&1)!=0;*enabled=(row[1]&2)!=0;
    return true;
}
bool gcn_netplay_row_predict(uint8_t row[GCN_NETPLAY_ROW_BYTES]) {
    GcnllrPad p;GcnllrKeyboardMouseInput m;bool connected,enabled;
    if(!gcn_netplay_row_unpack(row,&p,&connected,&m,&enabled))return false;
    m.yaw=m.pitch=0.f;m.visor_step=0;
    return gcn_netplay_row_pack(row,&p,connected,&m,enabled);
}
