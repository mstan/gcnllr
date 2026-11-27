/* SPDX-License-Identifier: MIT */
#include "gcnllr/netplay_input.h"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include <assert.h>
#include <math.h>
#include <string.h>
int main(void) {
    uint8_t row[32],other[32];
    GcnllrPad p={.buttons=0x1f7f,.stick_x=0,.stick_y=255,.substick_x=127,
        .substick_y=128,.trigger_l=37,.trigger_r=61},q;
    GcnllrKeyboardMouseInput m={.yaw=1.25f,.pitch=-2.5f,.strafe=.75f,.visor_step=-1,.lock_on=true},n;
    bool connected,mouse;
    assert(gcn_netplay_row_pack(row,&p,true,&m,true));
    assert(row[0]==1 && row[1]==3 && row[2]==0x1f && row[3]==0x7f);
    assert(row[8]==37 && row[9]==61 && row[12]==0x3f && row[13]==0xa0);
    assert(gcn_netplay_row_unpack(row,&q,&connected,&n,&mouse));
    assert(connected && mouse && q.buttons==p.buttons && (uint8_t)q.stick_x==0 &&
        (uint8_t)q.stick_y==255 && (uint8_t)q.substick_x==127 && (uint8_t)q.substick_y==128 &&
        q.trigger_l==37 && q.trigger_r==61 && n.yaw==m.yaw && n.pitch==m.pitch &&
        n.strafe==m.strafe && n.visor_step==-1 && n.lock_on);
    memcpy(other,row,32);assert(gcn_netplay_row_predict(other));
    assert(gcn_netplay_row_unpack(other,&q,&connected,&n,&mouse));
    assert(n.yaw==0 && n.pitch==0 && n.visor_step==0 && n.strafe==.75f && n.lock_on &&
        q.trigger_l==37 && q.trigger_r==61 && q.buttons==p.buttons);
    const unsigned reserved[]={10,11,26,27,28,29,30,31};
    for(unsigned i=0;i<sizeof(reserved)/sizeof(*reserved);++i) {
        memcpy(other,row,32);other[reserved[i]]=1;
        assert(!gcn_netplay_row_unpack(other,&q,&connected,&n,&mouse));
    }
    memcpy(other,row,32);other[0]=2;assert(!gcn_netplay_row_predict(other));
    memcpy(other,row,32);other[1]=7;assert(!gcn_netplay_row_predict(other));
    memcpy(other,row,32);other[25]=2;assert(!gcn_netplay_row_predict(other));
    m.yaw=NAN;m.pitch=-0.f;m.strafe=INFINITY;m.visor_step=20;
    assert(gcn_netplay_row_pack(other,&p,true,&m,true));
    assert(gcn_netplay_row_unpack(other,&q,&connected,&n,&mouse));
    assert(n.yaw==0 && n.pitch==0 && n.strafe==0 && n.visor_step==1);
    assert(other[12]==0 && other[16]==0);
    assert(gcn_netplay_row_pack(other,NULL,false,NULL,true));
    assert(gcn_netplay_row_unpack(other,&q,&connected,&n,&mouse));
    assert(!connected && !mouse && !q.buttons && (uint8_t)q.stick_x==128 &&
        (uint8_t)q.substick_y==128 && !q.trigger_l && !q.trigger_r);
    p.buttons=0x10000;assert(!gcn_netplay_row_pack(other,&p,true,NULL,false));
    return 0;
}
