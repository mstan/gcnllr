/* SPDX-License-Identifier: MIT
 * Transport/service-boundary fixture, not guest execution evidence.
 */
#include "gcnllr/recompcore_debug.h"
#include <chrono>
#include <cstdio>
static CPUState cpu{};
static u8 ram[4096]{};
static u64 fields{};
static void state(void*,GcnNativeDebugState* s) {s->fields=fields;s->cycles=fields*100;s->dispatches=fields*10;}
static void input(void*,const GcnllrPad* p,bool enabled) {
    ram[32]=u8(p->buttons);ram[33]=p->stick_x;ram[34]=p->substick_y;ram[35]=enabled;
}
static bool xfb(void*,u32* a,u32* w,u32* h,u32* stride) {*a=0;*w=2;*h=1;*stride=4;return true;}
int main() {
    cpu.ram=ram;cpu.ram_size=sizeof(ram);cpu.pc=0x81300000;
    ram[0]=82;ram[1]=90;ram[2]=82;ram[3]=240;
    GcnNativeDebugConfig config{};config.cpu=&cpu;config.state=state;config.input=input;config.xfb=xfb;
    auto* server=gcn_native_debug_start(&config,0);if(!server)return 2;
    std::printf("%u\n",gcn_native_debug_port(server));std::fflush(stdout);
    const auto end=std::chrono::steady_clock::now()+std::chrono::seconds(10);
    while(!gcn_native_debug_quit(server) && std::chrono::steady_clock::now()<end) {
        gcn_native_debug_pump(server);if(!gcn_native_debug_paused(server))fields++;
        gcn_native_debug_idle();
    }
    gcn_native_debug_stop(server);return 0;
}
