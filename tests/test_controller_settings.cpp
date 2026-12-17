// SPDX-License-Identifier: MIT
// Launcher fields <-> GameCube profile through recomp-input-core: live and
// model-only selections, recorded physical identity, and duplicate seats.
#include <SDL3/SDL.h>
#include "../src/title_launcher/controller_settings.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#define CHECK(value) do{if(!(value)){std::fprintf(stderr,"controller settings check failed: %d\n",__LINE__);std::abort();}}while(0)
namespace input=gcnllr::gamecube_input;
static ri_device pad(uint32_t id,const char* guid,const char* physical,const char* name) {
    ri_device device{};device.id=id;
    input::copy_text(device.guid,sizeof device.guid,guid);
    input::copy_text(device.physical_key,sizeof device.physical_key,physical);
    input::copy_text(device.name,sizeof device.name,name);
    return device;
}
int main() {
    auto pads=input::defaults();
    const std::vector<ri_device> devices{pad(3,"0300aaaa","path:A","Pad A"),pad(5,"0300aaaa","path:B","Pad B")};
    RecompLauncherCSettings settings{};
    gcnllr::controllers::read(settings,pads,devices);
    CHECK(settings.player_src[0]==1 && settings.player_src[1]==0);
    CHECK(settings.player_key_bind[0][input::A]==SDL_SCANCODE_X);
    CHECK(settings.player_pad_bind[0][input::A]==RECOMP_LAUNCHER_PAD_BUTTON(SDL_GAMEPAD_BUTTON_SOUTH));
    // Player 2 picks live pad B; player 3 picks the model with no instance.
    settings.player_src[1]=settings.player_src[2]=2;
    std::strcpy(settings.player_gamepad_guid[1],"0300aaaa");settings.player_gamepad_instance[1]=6;
    std::strcpy(settings.player_gamepad_guid[2],"0300aaaa");settings.player_gamepad_instance[2]=0;
    settings.player_pad_bind[1][input::A]=RECOMP_LAUNCHER_PAD_BUTTON(SDL_GAMEPAD_BUTTON_EAST);
    gcnllr::controllers::apply(pads,settings,devices);
    CHECK(input::device_key(pads[1])=="0300aaaa:path:B" && !std::strcmp(pads[1].name,"Pad B"));
    CHECK(input::device_key(pads[2])=="0300aaaa:path:A"); // the one unclaimed match
    CHECK(pads[1].pad_binding[input::A]==RI_BUTTON(SDL_GAMEPAD_BUTTON_EAST));
    RecompLauncherCSettings reread{};
    gcnllr::controllers::read(reread,pads,devices);
    CHECK(reread.player_gamepad_instance[1]==6 && reread.player_gamepad_instance[2]==4);
    // Both seats name pad A: the first keeps it, the second stays configured.
    reread.player_gamepad_instance[1]=4;
    gcnllr::controllers::apply(pads,reread,devices);
    CHECK(input::device_key(pads[1])=="0300aaaa:path:A" && input::device_key(pads[2])=="0300aaaa:path:A");
    RecompLauncherCSettings live{};
    gcnllr::controllers::read(live,pads,devices);
    CHECK(live.player_gamepad_instance[1]==4 && live.player_gamepad_instance[2]==0);
    // Keyboard and none clear the pad identity.
    live.player_src[1]=1;live.player_src[2]=0;
    gcnllr::controllers::apply(pads,live,devices);
    CHECK(input::device_key(pads[1])=="keyboard" && input::device_key(pads[2]).empty());
    std::puts("controller settings: launcher selection through recomp-input-core PASS");
}
