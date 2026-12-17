// SPDX-License-Identifier: MIT
#define GCNLLR_SDL_DISPLAY_BUILD 1
#define SDL_MAIN_HANDLED
#include "sdl_display.h"
#include "gamecube_input.hpp"
#include <retro_presentation/layout.hpp>
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {
struct Display {
    SDL_Window* window{};
    SDL_Renderer* renderer{};
    SDL_Texture* texture{};
    SDL_ThreadID owner{};
    SDL_InitFlags initialized{};
    GcnllrDisplayStatus status{};
    std::vector<Uint32> pixels;
    Uint32 width{},height{};
    bool active{},busy{},hidden{};
} s;
// Port 1 of the shared GameCube controller policy (recomp-input-core).
gcnllr::gamecube_input::ControllerPorts pads;

void neutral() {
    s.status.pad={};
    s.status.pad.stick_x=s.status.pad.stick_y=128;
    s.status.pad.substick_x=s.status.pad.substick_y=128;
}
bool owner() {return s.owner==SDL_GetCurrentThreadID();}
bool failure(const char* operation) {
    std::fprintf(stderr,"[sdl-display] %s: %s\n",operation,SDL_GetError());
    s.status.failed=1;return false;
}
void release() {
    pads.stop();
    if(s.texture)SDL_DestroyTexture(s.texture);
    if(s.renderer)SDL_DestroyRenderer(s.renderer);
    if(s.window)SDL_DestroyWindow(s.window);
    s.texture=nullptr;s.renderer=nullptr;s.window=nullptr;
    // Balance our subsystem references only. In particular, never SDL_Quit:
    // the independently installed audio output may still be using SDL.
    if(s.initialized)SDL_QuitSubSystem(s.initialized);
    s.initialized=0;s.active=false;s.width=s.height=0;
    std::vector<Uint32>().swap(s.pixels);
}
void input() {
    neutral();
    if(s.hidden || !pads.active() || !(SDL_GetWindowFlags(s.window)&SDL_WINDOW_INPUT_FOCUS))return;
    pads.poll(SDL_GetKeyboardState(nullptr));
    s.status.pad=pads.input().ports[0];
}
void events() {
    SDL_Event event;
    while(SDL_PollEvent(&event)) {
        if(event.type==SDL_EVENT_QUIT || (event.type==SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
            event.window.windowID==SDL_GetWindowID(s.window)))s.status.quit=1;
    }
    input();
}
bool render_readback(const SDL_FRect& dst) {
    // Read the renderer's actual composed backbuffer before present. This is
    // deliberately diagnostic work for hidden contracts, not source sampling.
    SDL_Surface* surface=SDL_RenderReadPixels(s.renderer,nullptr);
    if(!surface)return failure("render readback");
    Uint32 samples[3]{};
    bool ok=true;
    for(int i=0;i<3;i++) {
        const float fraction=i==0 ? .125f:i==1 ? .5f:.875f;
        const int x=std::clamp(int(dst.x+dst.w*fraction),0,surface->w-1);
        const int y=std::clamp(int(dst.y+dst.h*.5f),0,surface->h-1);
        Uint8 r,g,b,a;
        if(!SDL_ReadSurfacePixel(surface,x,y,&r,&g,&b,&a)){ok=false;break;}
        samples[i]=(Uint32(a)<<24)|(Uint32(r)<<16)|(Uint32(g)<<8)|b;
    }
    SDL_DestroySurface(surface);
    if(!ok)return failure("readback pixel");
    std::copy_n(samples,3,s.status.sample_argb);s.status.readback_ready=1;
    return true;
}
int start(const GcnllrDisplayConfig* config) {
    if(!config || config->abi!=GCNLLR_DISPLAY_ABI || s.active || s.busy)return 0;
    s.status={};neutral();s.owner=SDL_GetCurrentThreadID();s.hidden=config->hidden!=0;s.busy=true;
    SDL_SetMainReady();
    bool ok=SDL_InitSubSystem(SDL_INIT_VIDEO);
    if(ok)s.initialized=SDL_INIT_VIDEO;
    else failure("video initialization");
    if(ok && !s.hidden) {
        if(SDL_InitSubSystem(SDL_INIT_GAMEPAD))s.initialized|=SDL_INIT_GAMEPAD;
        else ok=failure("gamepad initialization");
    }
    if(ok && !s.hidden) {
        const char* profile=std::getenv("GCNLLR_CONTROLLER_PROFILE");
        if(!(profile && *profile ? pads.start(profile) : pads.start_default())) {
            SDL_SetError("Unable to load the GameCube controller profile");
            ok=failure("controller ports");
        }
    }
    if(ok) {
        s.window=SDL_CreateWindow(config->title ? config->title:"Nintendo GameCube",800,600,
            SDL_WINDOW_RESIZABLE|(s.hidden ? SDL_WINDOW_HIDDEN:0));
        if(!s.window)ok=failure("window creation");
    }
    if(ok) {
        s.renderer=SDL_CreateRenderer(s.window,nullptr);
        if(!s.renderer)ok=failure("renderer creation");
    }
    if(!ok)release();
    s.active=ok;s.busy=false;return ok;
}
int publish(const Uint8* bytes,Uint32 width,Uint32 height,Uint32 stride) {
    if(!s.active || !owner() || s.busy || s.status.failed || s.status.quit || !bytes ||
       !width || !height || width>2048 || height>2048 || (width&1u) ||
       stride<width*2u || stride>16384)return 0;
    s.busy=true;
    bool ok=true;
    try {
        events();
        if(s.status.quit){s.busy=false;return 0;}
        s.pixels.resize(size_t(width)*height);
        auto clamp=[](int value){return Uint32(std::clamp(value,0,255));};
        for(Uint32 y=0;y<height;y++)for(Uint32 x=0;x<width;x++) {
            const Uint8* pair=bytes+size_t(y)*stride+(x&~1u)*2u;
            const int c=int(pair[(x&1u) ? 2:0])-16,d=int(pair[1])-128,e=int(pair[3])-128;
            const auto r=clamp((298*c+409*e+128)>>8),g=clamp((298*c-100*d-208*e+128)>>8),b=clamp((298*c+516*d+128)>>8);
            s.pixels[size_t(y)*width+x]=0xff000000u|(r<<16)|(g<<8)|b;
        }
        if(!s.hidden && (SDL_GetWindowFlags(s.window)&SDL_WINDOW_MINIMIZED)) {
            ++s.status.published;s.busy=false;return 1;
        }
        if(width!=s.width || height!=s.height) {
            if(s.texture)SDL_DestroyTexture(s.texture);
            s.texture=SDL_CreateTexture(s.renderer,SDL_PIXELFORMAT_ARGB8888,SDL_TEXTUREACCESS_STREAMING,int(width),int(height));
            if(!s.texture)ok=failure("texture creation");
            else if(!SDL_SetTextureScaleMode(s.texture,SDL_SCALEMODE_NEAREST) ||
                !SDL_SetTextureBlendMode(s.texture,SDL_BLENDMODE_NONE))ok=failure("texture configuration");
            s.width=width;s.height=height;
        }
        int output_w=0,output_h=0;
        if(ok && (!SDL_GetCurrentRenderOutputSize(s.renderer,&output_w,&output_h) || output_w<=0 || output_h<=0))ok=failure("output size");
        SDL_FRect dst{};
        if(ok) {
            const auto layout=retro::presentation::compute_adaptive_presentation_layout(
                output_w,output_h,int(width),int(height));
            dst={float(layout.x),float(layout.y),float(layout.width),float(layout.height)};
            ok=SDL_UpdateTexture(s.texture,nullptr,s.pixels.data(),int(width*4u)) &&
                SDL_SetRenderDrawColor(s.renderer,0,0,0,255) && SDL_RenderClear(s.renderer) &&
                SDL_RenderTexture(s.renderer,s.texture,nullptr,&dst);
            if(!ok)failure("scanout rendering");
        }
        if(ok && s.hidden)ok=render_readback(dst);
        if(ok && !SDL_RenderPresent(s.renderer))ok=failure("present");
        if(ok){++s.status.published;++s.status.presented;}
    } catch(...) {SDL_SetError("Unable to allocate bounded scanout storage");ok=failure("scanout allocation");}
    s.busy=false;return ok;
}
void status(GcnllrDisplayStatus* out) {
    if(!out)return;
    if(s.active && (!owner() || s.busy)){*out={};out->failed=1;return;}
    if(s.active){s.busy=true;events();s.busy=false;}
    *out=s.status;
}
void stop() {
    if(!s.active || !owner() || s.busy)return;
    s.busy=true;release();s.busy=false;
}
const GcnllrDisplayApi api{GCNLLR_DISPLAY_ABI,start,publish,status,stop};
}
SWDISPLAY_API const GcnllrDisplayApi* gcnllr_display_get_api(Uint32 abi) {
    return abi==GCNLLR_DISPLAY_ABI ? &api:nullptr;
}
SWDISPLAY_API const char* gcnllr_sdl_display_identity_v1() {return "sdl3-display2-owner-yuy2-v1";}
