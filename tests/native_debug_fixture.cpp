/* SPDX-License-Identifier: MIT
 * Transport/service-boundary fixture, not guest execution evidence.
 */
#include "gcnllr/recompcore_debug.h"
#include <cstdio>
#include <cstring>
static CPUState cpu{};
static u8 ram[4096]{};
static u64 fields{};
static GcnFrameCostRing costs{};
static void state(void*,GcnNativeDebugState* s) {
    s->fields=fields;s->cycles=fields*100;s->dispatches=fields*10;
    s->native_resume[GCN_RESUME_SELF_SAVED]=fields*4;
}
static void input(void*,const GcnllrPad* p,bool enabled) {
    ram[32]=u8(p->buttons);ram[33]=p->stick_x;ram[34]=p->substick_y;ram[35]=enabled;
}
static bool controller(void*,u32 port,const GcnllrPad* pad,bool connected) {
    auto* state=ram+40+4*port;
    state[0]=u8(pad->buttons>>8);state[1]=pad->stick_x;
    state[2]=pad->trigger_l;state[3]=connected;
    return true;
}
static bool xfb(void*,u32* a,u32* w,u32* h,u32* stride) {*a=0;*w=2;*h=1;*stride=4;return true;}
static bool write_ram(void*,u32 offset,const u8* bytes,u32 size) {
    std::memcpy(ram+offset,bytes,size);return true;
}
int main() {
    cpu.ram=ram;cpu.ram_size=sizeof(ram);cpu.pc=0x81300000;
    ram[0]=82;ram[1]=90;ram[2]=82;ram[3]=240;
    GcnNativeDebugConfig config{};config.cpu=&cpu;config.state=state;config.input=input;config.xfb=xfb;
    config.controller=controller;
    config.write_ram=write_ram;
    config.frame_cost=&costs;
    config.replay_ticks=true;
    auto* server=gcn_native_debug_start(&config,0);if(!server)return 2;
    std::printf("%u\n",gcn_native_debug_port(server));std::fflush(stdout);
    while(!gcn_native_debug_quit(server)) {
        gcn_native_debug_pump(server);
        if(!gcn_native_debug_paused(server)) {
            ++fields;
            auto& sample=costs.samples[fields%GCN_FRAME_COST_CAPACITY];
            sample.field=fields;
            sample.phase_ns[GCN_FRAME_GUEST]=100;
            sample.work.draws=2;
            sample.work.native_resume[GCN_RESUME_SELF_SAVED]=4;
            sample.work.sampled_resumes=1;
            sample.work.resume_sample_ns=75;
            costs.last_field=fields;
            gcn_native_debug_replay_tick(server);
        }
        gcn_native_debug_idle();
    }
    gcn_native_debug_stop(server);return 0;
}
