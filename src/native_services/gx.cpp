// SPDX-License-Identifier: MIT
#include "gcnllr/native_gx.h"
#include "texture_encode.hpp"
#include "raster_viewport.hpp"
#include "gpu_bridge.hpp"
#include "gfx/gxcore_draw.hpp"
#include <gxruntime/aurora_recomp/retail_gx_frontend.hpp>
#include <gxruntime/gxcore/gxcore.hpp>
#include <aurora/aurora.h>
#include <aurora/event.h>
#include <aurora/gfx.h>
#include <dolphin/gx.h>
#include <dolphin/vi.h>
#include <SDL3/SDL.h>
#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace aurora::gfx::gxcore {
bool submit_draw_plan(const gxruntime::gxcore::DrawPlan&);
void copy_efb_to_texture(const gxruntime::gxcore::EfbCopyCommand&);
std::vector<uint8_t> read_efb_copy(const gxruntime::gxcore::EfbCopyCommand&);
void reset_texture_cache();
void note_frame_presented();
}
namespace aurora::gx::fifo { void drain(); }
namespace {
using Clock = std::chrono::steady_clock;
using gxruntime::aurora_recomp::RetailGxFrontend;
using gxruntime::gxcore::GxCoreSink;
void flush_display_copies();
GcnllrNativeGxConfig config{};
GcnllrNativeGxStatus state{};
std::unique_ptr<RetailGxFrontend> frontend;
// The trace observer runs before packets execute. Deliver hardware effects
// through the packet sink instead, after all preceding draws and copies.
class MachineSink final : public gxruntime::aurora_recomp::AuroraRenderSink {
public:
    GxCoreSink core;
    std::array<uint32_t,256> bp{};
    std::array<bool,256> bp_seen{};
    uint64_t duplicate_draw_states{};
    gxruntime::aurora_recomp::RenderResourcePacket texture{};
    bool texture_seen{};
    uint64_t duplicate_textures{};
    uint64_t cache_placement_states{};
    // CPU/DMA writers cannot run during one FIFO service entry. A repeated
    // binding within that entry therefore sees the same actual texture bytes.
    // Never carry this assumption across an entry or a GPU-to-MEM1 write.
    void memory_boundary() {texture_seen=false;}
    bool submit_packet(const gxruntime::aurora_recomp::RenderPacket& packet) override {
        using namespace gxruntime::aurora_recomp;
        if (packet.kind==RenderPacketKind::Resource) {
            const auto& r=packet.resource;
            if (r.kind==RenderResourceKind::Texture) {
                const auto& previous=texture;
                const bool same=texture_seen && previous.index==r.index && previous.address==r.address &&
                    previous.size==r.size && previous.format==r.format &&
                    previous.width==r.width && previous.height==r.height &&
                    previous.tlut_address==r.tlut_address && previous.tlut_format==r.tlut_format &&
                    previous.tlut_entries==r.tlut_entries;
                if (same) {++duplicate_textures;return !state.failed;}
                texture=r;texture_seen=true;
            } else if (r.kind==RenderResourceKind::Tlut || r.kind==RenderResourceKind::CopyDestination) {
                memory_boundary();
            }
        }
        const bool is_bp=packet.kind==RenderPacketKind::State && packet.state.kind==RenderStateKind::BpReg;
        // The retail frontend has already resolved BP masks. These registers
        // are plain draw state: an identical write need not dirty
        // the core's replay list or prevent draw fusion. Keep first writes,
        // all other registers and the machine's BP notification. TEV's
        // aliased color/konst banks are NOT eligible.
        const auto reg=packet.state.index;
        const bool texture_state=(reg>=0x80 && reg<=0x97) || (reg>=0xA0 && reg<=0xB7);
        const bool draw_state=texture_state || reg==0 || (reg>=0x28 && reg<=0x44) ||
            (reg>=0xC0 && reg<=0xDF) || reg==0xF3;
        const bool duplicate=is_bp && draw_state && bp_seen[reg] && bp[reg]==packet.state.value;
        // TX_SETIMAGE1/2 choose hardware TMEM cache placement. The native
        // renderer resolves actual image bytes independently and reads none
        // of these registers. Retain the frontend/machine writes, but do not
        // treat cache-region rotation as a shader/geometry state change.
        const bool cache_placement=is_bp && ((reg>=0x8C && reg<=0x93) || (reg>=0xAC && reg<=0xB3));
        if (is_bp && (packet.state.index==0x20 || packet.state.index==0x21 || packet.state.index==0x59) &&
            packet.state.index<bp.size() && bp[packet.state.index]!=packet.state.value)
            core.flush_frame();
        if (is_bp && packet.state.index<bp.size()) {
            bp[packet.state.index]=packet.state.value;bp_seen[packet.state.index]=true;
        }
        if (is_bp && (packet.state.index==0x45 || packet.state.index==0x47 || packet.state.index==0x48)) {
            core.flush_frame();flush_display_copies();
        }
        if (cache_placement) ++cache_placement_states;
        else if (duplicate) ++duplicate_draw_states;
        else if (!core.submit_packet(packet)) return false;
        if (is_bp && config.bp_write) config.bp_write(config.user,packet.state.index,packet.state.value);
        return !state.failed;
    }
};
std::unique_ptr<MachineSink> sink;
struct MemoryEpoch {uint32_t address,size;uint64_t epoch;bool valid;};
std::vector<MemoryEpoch> memory_epochs;
bool memory_epoch(uint32_t address,uint32_t size,uint64_t* epoch) {
    // The machine tracker already versions whole pages. Share the same query
    // for texture subranges on those pages during this synchronous entry.
    // A writer still ends the entry or explicitly clears this memo below.
    const uint32_t offset=address&0x1FFFFFFFu;
    if(size && offset<config.mem1_size && size<=config.mem1_size-offset) {
        const uint32_t first=address&~4095u;
        const uint64_t end=(uint64_t(address)+size+4095u)&~uint64_t(4095u);
        if(end<=uint64_t(UINT32_MAX)+1u) {address=first;size=uint32_t(end-first);}
    }
    for (const auto& entry:memory_epochs) if (entry.address==address && entry.size==size) {
        ++state.epoch_cached;*epoch=entry.epoch;return entry.valid;
    }
    uint64_t value{};++state.epoch_queries;
    const bool valid=config.memory_epoch && config.memory_epoch(config.user,address,size,&value);
    if (memory_epochs.size()<64) memory_epochs.push_back({address,size,value,valid});
    *epoch=value;return valid;
}
DolGuestAddressResolver resolver{};
bool initialized{}, frame_open{};
std::vector<uint8_t> xfb;
Clock::time_point last_events{};
SDL_Gamepad* gamepad{};
FILE* frame_times{};
std::array<char,4u*1024u*1024u> frame_times_buffer;
bool profile{};
struct Cost {uint64_t calls{},wall_ns{},cpu_cycles{};};
Cost fifo_cost,draw_cost,copy_cost,present_cost;
struct Measure {
    Cost& cost;Clock::time_point start;uint64_t cycles{};
    explicit Measure(Cost& value):cost(value) {
        if (!profile) return;
        start=Clock::now();
#ifdef _WIN32
        QueryThreadCycleTime(GetCurrentThread(),&cycles);
#endif
    }
    ~Measure() {
        if (!profile) return;
        ++cost.calls;cost.wall_ns+=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
#ifdef _WIN32
        uint64_t end{};QueryThreadCycleTime(GetCurrentThread(),&end);cost.cpu_cycles+=end-cycles;
#endif
    }
};

void fail(const char* message) {
    std::fprintf(stderr,"gcnllr native GX: %s\n",message);
    state.failed=1;
}
void log_message(AuroraLogLevel level,const char* module,const char* message,unsigned length) {
    if (level==LOG_INFO && !std::strcmp(module,"aurora::gfx") && length>=17 &&
        !std::strncmp(message,"Segmenting frame ",17)) return;
    std::fprintf(stderr,"[native-gx:%s] %.*s\n",module,int(length),message);
    if (level==LOG_FATAL) state.failed=1;
}
bool resolve(void*,uint32_t address,uint32_t size,DolGuestAddressSpace space,
             DolGuestResourceKind resource,DolGuestResolvedRange* out) {
    uint32_t offset;
    if (address<config.mem1_size) offset=address;
    else if (address>=0x80000000u && address-0x80000000u<config.mem1_size) offset=address-0x80000000u;
    else if (address>=0xC0000000u && address-0xC0000000u<config.mem1_size) offset=address-0xC0000000u;
    else return false;
    if (size>config.mem1_size-offset) return false;
    *out={config.mem1+offset,address,size,config.mem1_size-offset,space,resource};
    return true;
}
void pump(bool force=false) {
    if (!initialized || (!force && Clock::now()-last_events<std::chrono::milliseconds(4))) return;
    last_events=Clock::now();
    for (const auto* event=aurora_update();event && event->type!=AURORA_NONE;++event)
        if (event->type==AURORA_EXIT) state.quit=1;
    auto& pad=state.pad;
    if (config.hidden) {pad={};pad.stick_x=pad.stick_y=pad.substick_x=pad.substick_y=128;return;}
    const bool* keys=SDL_GetKeyboardState(nullptr);
    pad={}; pad.stick_x=uint8_t(128+100*(int(keys[SDL_SCANCODE_RIGHT])-int(keys[SDL_SCANCODE_LEFT])));
    pad.stick_y=uint8_t(128+100*(int(keys[SDL_SCANCODE_UP])-int(keys[SDL_SCANCODE_DOWN])));
    pad.substick_x=uint8_t(128+100*(int(keys[SDL_SCANCODE_L])-int(keys[SDL_SCANCODE_J])));
    pad.substick_y=uint8_t(128+100*(int(keys[SDL_SCANCODE_I])-int(keys[SDL_SCANCODE_K])));
    if (keys[SDL_SCANCODE_X]) pad.buttons|=0x100;
    if (keys[SDL_SCANCODE_Z]) pad.buttons|=0x200;
    if (keys[SDL_SCANCODE_C]) pad.buttons|=0x400;
    if (keys[SDL_SCANCODE_V]) pad.buttons|=0x800;
    if (keys[SDL_SCANCODE_RETURN]) pad.buttons|=0x1000;
    if (keys[SDL_SCANCODE_A]) pad.buttons|=0x10; // Z
    if (keys[SDL_SCANCODE_S]) { pad.buttons|=0x40; pad.trigger_l=255; }
    if (keys[SDL_SCANCODE_D]) { pad.buttons|=0x20; pad.trigger_r=255; }
    if (keys[SDL_SCANCODE_KP_4]) pad.buttons|=1;
    if (keys[SDL_SCANCODE_KP_6]) pad.buttons|=2;
    if (keys[SDL_SCANCODE_KP_2]) pad.buttons|=4;
    if (keys[SDL_SCANCODE_KP_8]) pad.buttons|=8;
    if (gamepad && !SDL_GamepadConnected(gamepad)) { SDL_CloseGamepad(gamepad); gamepad=nullptr; }
    if (!gamepad) {
        int count=0; auto* ids=SDL_GetGamepads(&count);
        if (ids && count) gamepad=SDL_OpenGamepad(ids[0]);
        SDL_free(ids);
    }
    if (gamepad) {
        auto axis=[&](SDL_GamepadAxis a,bool invert=false) {
            int value=SDL_GetGamepadAxis(gamepad,a);
            if (value>-4096 && value<4096) return uint8_t(128);
            if (invert) value=-value;
            return uint8_t(std::clamp(128+value/256,0,255));
        };
        auto pressed=[&](SDL_GamepadButton b){return SDL_GetGamepadButton(gamepad,b);};
        auto merge_axis=[&](uint8_t& output,SDL_GamepadAxis a,bool invert=false) {
            const auto value=axis(a,invert);if (value!=128) output=value;
        };
        merge_axis(pad.stick_x,SDL_GAMEPAD_AXIS_LEFTX);merge_axis(pad.stick_y,SDL_GAMEPAD_AXIS_LEFTY,true);
        merge_axis(pad.substick_x,SDL_GAMEPAD_AXIS_RIGHTX);merge_axis(pad.substick_y,SDL_GAMEPAD_AXIS_RIGHTY,true);
        if (pressed(SDL_GAMEPAD_BUTTON_SOUTH)) pad.buttons|=0x100;
        if (pressed(SDL_GAMEPAD_BUTTON_EAST)) pad.buttons|=0x200;
        if (pressed(SDL_GAMEPAD_BUTTON_WEST)) pad.buttons|=0x400;
        if (pressed(SDL_GAMEPAD_BUTTON_NORTH)) pad.buttons|=0x800;
        if (pressed(SDL_GAMEPAD_BUTTON_START)) pad.buttons|=0x1000;
        if (pressed(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)) pad.buttons|=0x10;
        if (pressed(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER)) pad.buttons|=0x40;
        if (pressed(SDL_GAMEPAD_BUTTON_DPAD_LEFT)) pad.buttons|=1;
        if (pressed(SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) pad.buttons|=2;
        if (pressed(SDL_GAMEPAD_BUTTON_DPAD_DOWN)) pad.buttons|=4;
        if (pressed(SDL_GAMEPAD_BUTTON_DPAD_UP)) pad.buttons|=8;
        pad.trigger_l=std::max(pad.trigger_l,uint8_t(std::max(0,int(SDL_GetGamepadAxis(gamepad,SDL_GAMEPAD_AXIS_LEFT_TRIGGER)))/128));
        pad.trigger_r=std::max(pad.trigger_r,uint8_t(std::max(0,int(SDL_GetGamepadAxis(gamepad,SDL_GAMEPAD_AXIS_RIGHT_TRIGGER)))/128));
        if (pad.trigger_l>=230) pad.buttons|=0x40;
        if (pad.trigger_r>=230) pad.buttons|=0x20;
    }
}
void plan(const gxruntime::gxcore::DrawPlan& draw,void*) {
    Measure measurement(draw_cost);
    // The core distinguishes valid zero-fragment primitives from unsupported
    // draws in its reason/counters, but represents both with ok=false. Accept
    // only these explicit topology no-ops, never an arbitrary failed plan.
    if (!draw.ok && draw.indices.empty() && draw.skip_reason) {
        constexpr const char* noops[]={"incomplete quad no-op","incomplete triangle no-op",
            "incomplete triangle strip no-op","incomplete triangle fan no-op",
            "incomplete line no-op","incomplete line strip no-op","incomplete point no-op"};
        for (const char* reason:noops)
            if (std::strcmp(draw.skip_reason,reason)==0) return;
    }
    if (state.draws<2 && draw.vertices.size()>=8) {
        const auto& k=draw.pipeline.shader;const float* v=draw.vertices.data();
        std::fprintf(stderr,"[native-gx-plan] position=%.2f,%.2f,%.2f color=%.2f,%.2f,%.2f,%.2f chans=%u captured=%u mat=%u light=%u ras=%u cc_d=%u ac_d=%u\n",
            v[0],v[1],v[2],v[4],v[5],v[6],v[7],k.num_color_chans,k.chan_captured_mask,
            k.litchan[0].matsource,k.litchan[0].enablelighting,k.tev_stages[0].tevorders_colorchan,
            k.tev_stages[0].cc_d,k.tev_stages[0].ac_d);
    }
    const auto origin=draw.viewport_valid && draw.scissor_valid
        ? gcnllr::raster_origin(draw.viewport,sink->bp[0x20],sink->bp[0x21],sink->bp[0x59]) : gcnllr::RasterOrigin{};
    const gxruntime::gxcore::DrawPlan* submitted=&draw;
    if (draw.viewport_valid && (origin.x!=342 || origin.y!=342)) {
        static thread_local gxruntime::gxcore::DrawPlan adjusted;
        adjusted=draw;
        gcnllr::remap_raster_viewport(adjusted.constants.projection,adjusted.viewport,origin,640,480);
        adjusted.constants_id=0;
        submitted=&adjusted;
    }
    if (!draw.ok || !aurora::gfx::gxcore::submit_draw_plan(*submitted)) {
        fail(draw.skip_reason ? draw.skip_reason : "native draw rejected");
        return;
    }
    ++state.draws;
}
struct PendingDisplay {uint32_t destination,width,height,stride;float yscale;};
std::vector<PendingDisplay> pending_displays;
void display_readback(const gxruntime::gxcore::EfbCopyCommand& copy) {
    if (pending_displays.size()>=16) flush_display_copies();
    const auto& bp=sink->bp;
    const uint32_t scale=bp[0x4E]&0xFFFFu;
    const bool invert=(bp[0x52]&(1u<<10))!=0;
    const float yscale=invert ? (scale ? 256.f/float(scale) : 1.f) : float(scale)/256.f;
    const uint32_t h=uint32_t(float(copy.height)*yscale),w=copy.width;
    const uint32_t stride=(bp[0x4D]&0x3FFu)<<5;
    if (!w || !h || (w&1) || w>640 || h>576 || stride<w*2 || stride>2048)
        throw std::runtime_error("Invalid guest XFB dimensions/stride");
    gcnllr::gpu_bridge::record_display_copy(copy);
    pending_displays.push_back({(bp[0x4B]&0x1FFFFFu)<<5,w,h,stride,yscale});
    ++state.display_copies;
}
void flush_display_copies() {
    if (pending_displays.empty()) return;
    const auto start=Clock::now();
    auto images=gcnllr::gpu_bridge::take_display_copies();
    state.readback_ns+=std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now()-start).count();
    if (images.size()!=pending_displays.size()) throw std::runtime_error("GPU display-copy fence mismatch");
    for (size_t i=0;i<images.size();i++) {
        const auto& image=images[i];const auto& copy=pending_displays[i];
        const auto w=copy.width,h=copy.height,stride=copy.stride;
        if (image.width!=w || !image.height || image.yuy2.size()!=size_t(w)*image.height*2)
            throw std::runtime_error("GPU display-copy byte geometry mismatch");
        xfb.resize(size_t(stride)*h);
        for (uint32_t y=0;y<h;y++) {
          const size_t sy=std::min(size_t(image.height-1),size_t(float(y)/copy.yscale+0.5f));
          std::memcpy(xfb.data()+size_t(y)*stride,image.yuy2.data()+sy*w*2,w*2);
        }
        if (!config.write_copy(config.user,copy.destination,xfb.data(),uint32_t(xfb.size()),1,w,h,stride))
            throw std::runtime_error("Machine rejected completed GPU XFB write");
        memory_epochs.clear();
        sink->memory_boundary();
    }
    pending_displays.clear();
}
void copy(const gxruntime::gxcore::EfbCopyCommand& command,void*) {
    Measure measurement(copy_cost);
    if (command.format==0xFu) { display_readback(command); return; }
    flush_display_copies();
    aurora::gfx::gxcore::copy_efb_to_texture(command);
    const auto bytes=aurora::gfx::gxcore::read_efb_copy(command);
    if (bytes.empty()) throw std::runtime_error("Native texture-copy CPU materialization is unsupported");
    const auto tile=gcnllr::native_copy_layout(command.format);
    const uint32_t row_bytes=((command.destination_width+tile.width-1)/tile.width)*tile.bytes;
    const uint32_t rows=(command.destination_height+tile.height-1)/tile.height;
    const uint32_t stride=(sink->bp[0x4D]&0x3FFu)<<5;
    if (!stride || size_t(row_bytes)*rows!=bytes.size() ||
        uint64_t(command.dest_address)+uint64_t(rows-1)*stride+row_bytes>config.mem1_size)
        throw std::runtime_error("Invalid native texture-copy MEM1 layout");
    for (uint32_t row=0;row<rows;row++) {
        if (!config.write_copy(config.user,command.dest_address+row*stride,bytes.data()+size_t(row)*row_bytes,
                               row_bytes,0,0,0,0))
            throw std::runtime_error("Machine rejected GPU texture-copy write");
        memory_epochs.clear();
        sink->memory_boundary();
    }
    ++state.texture_copies;
}
void stop() {
    if (initialized) {try {flush_display_copies();} catch (const std::exception& e) {fail(e.what());}}
    if (initialized && profile) {
        const Cost* costs[]={&fifo_cost,&draw_cost,&copy_cost,&present_cost};
        const char* names[]={"fifo-inclusive","draw","copy","present"};
        for (unsigned i=0;i<4;i++) std::fprintf(stderr,"[native-gx-cost] %s calls=%llu wall_ms=%.3f cpu_cycles=%llu\n",
            names[i],(unsigned long long)costs[i]->calls,double(costs[i]->wall_ns)/1e6,
            (unsigned long long)costs[i]->cpu_cycles);
    }
    if (initialized) std::fprintf(stderr,"[native-gx-summary] draws=%llu copies=%llu presents=%llu readback_ms=%.3f\n",
        (unsigned long long)state.draws,(unsigned long long)state.display_copies,
        (unsigned long long)state.presents,double(state.readback_ns)/1e6);
    const auto& cache=aurora::gfx::gxcore::texture_cache_stats();
    if (initialized) std::fprintf(stderr,"[native-gx-cache] generation_hits=%llu hashes=%llu epoch_queries=%llu epoch_cached=%llu\n",
        cache.generation_hits,cache.hashed_lookups,(unsigned long long)state.epoch_queries,(unsigned long long)state.epoch_cached);
    if (initialized && sink) std::fprintf(stderr,"[native-gx-state] duplicate_draw_states=%llu duplicate_textures=%llu cache_placement_states=%llu\n",
        (unsigned long long)sink->duplicate_draw_states,(unsigned long long)sink->duplicate_textures,
        (unsigned long long)sink->cache_placement_states);
    if (initialized && frame_open) { gcnllr::gpu_bridge::finish();frame_open=false; }
    frontend.reset(); sink.reset();
    if (gamepad) { SDL_CloseGamepad(gamepad);gamepad=nullptr; }
    if (initialized) { gcnllr::gpu_bridge::release();aurora_shutdown();initialized=false; }
    if (frame_times) {std::fclose(frame_times);frame_times=nullptr;}
    frame_open=false;
}
int start(const GcnllrNativeGxConfig* input) {
    if (!input || input->abi!=GCNLLR_NATIVE_GX_ABI || initialized || !input->mem1 ||
        input->mem1_size!=24u*1024u*1024u || !input->write_copy || !input->data_directory || !input->cache_directory) return 0;
    config=*input;state={};
    profile=std::getenv("GCNLLR_GX_PROFILE")!=nullptr;
    fifo_cost={};draw_cost={};copy_cost={};present_cost={};
    try {
        SDL_SetMainReady();
        SDL_SetHint("GCNLLR_RENDER_HIDDEN",input->hidden ? "1" : "0");
        SDL_SetHint("GCNLLR_VALIDATE_GPU",std::getenv("GCNLLR_GPU_VALIDATE") ? "1" : "0");
#ifdef _WIN32
        HMODULE module{};char path[32768]{};
        if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<const char*>(&config),&module) || !GetModuleFileNameA(module,path,sizeof(path)))
            throw std::runtime_error("Native graphics runtime directory is unavailable");
        std::string runtime_path(path);
        runtime_path.resize(runtime_path.find_last_of("\\/")+1);
        SDL_SetHint("GCNLLR_NATIVE_RUNTIME_DIR",runtime_path.c_str());
        const unsigned system_length=GetSystemDirectoryA(path,sizeof(path));
        if (!system_length || system_length+2>=sizeof(path)) throw std::runtime_error("System runtime directory is unavailable");
        path[system_length]='\\';path[system_length+1]=0;
        SDL_SetHint("GCNLLR_SYSTEM_RUNTIME_DIR",path);
#endif
        AuroraConfig settings{};
        settings.appName=input->title;settings.userPath=input->data_directory;settings.cachePath=input->cache_directory;
#if defined(GCNLLR_GPU_VULKAN)
        settings.desiredBackend=BACKEND_VULKAN;
#elif defined(_WIN32)
        settings.desiredBackend=BACKEND_D3D12;
#elif defined(__APPLE__)
        settings.desiredBackend=BACKEND_METAL;
#else
        settings.desiredBackend=BACKEND_VULKAN;
#endif
        settings.windowWidth=800;settings.windowHeight=600;
        settings.vsync=false;settings.startFullscreen=false;settings.pauseOnFocusLost=false;
        settings.allowJoystickBackgroundEvents=true;settings.logLevel=LOG_INFO;settings.logCallback=log_message;
        auto info=aurora_initialize(0,nullptr,&settings);
        initialized=true;
        if (!info.window) throw std::runtime_error("Aurora did not create a native GPU window");
        if (info.backend==BACKEND_NULL) throw std::runtime_error("A real GPU backend is required");
        if (info.backend!=settings.desiredBackend) throw std::runtime_error("Requested native GPU backend is unavailable");
        if (input->hidden) SDL_HideWindow(info.window);
        gcnllr::gpu_bridge::initialize();
        GXInit(nullptr,0);
        GXSetCopyClear(GXColor{0,0,0,255},0xFFFFFFu);
        GXRenderModeObj mode{};mode.viTVmode=VI_TVMODE_NTSC_PROG;
        mode.fbWidth=mode.viWidth=640;mode.efbHeight=mode.xfbHeight=mode.viHeight=480;
        VIConfigure(&mode);
        aurora_set_frame_buffer_scale(1.0f);
        aurora_set_frame_interpolation(false);
        aurora_set_bloom(false);aurora_set_far_blur(false);aurora_set_ambient_occlusion(false);
        /* Consume the host SDK's initialization commands before retail GX
         * owns the renderer. Delaying this until end_frame overwrites the
         * guest's copy-clear with GXInit's grey default after its first copy. */
        dol_guest_address_resolver_init_callback(&resolver,resolve,nullptr);
        frontend=std::make_unique<RetailGxFrontend>(resolver);
        frontend->set_packet_drain_enabled(true);
        sink=std::make_unique<MachineSink>();
        sink->core.set_guest_resolver(&resolver);sink->core.set_plan_observer(plan,nullptr);sink->core.set_copy_observer(copy,nullptr);
        aurora::gfx::gxcore::reset_texture_cache();
        memory_epochs.clear();
        aurora::gfx::gxcore::set_texture_dirty_epoch_observer(memory_epoch);
        aurora::gfx::gxcore::set_efb_copy_epoch_observer(memory_epoch);
        frame_open=aurora_begin_frame();
        if (!frame_open) throw std::runtime_error("Initial native GPU frame failed");
        aurora::gx::fifo::drain();
        if (const auto* path=std::getenv("GCNLLR_FRAME_TIMES")) {
            frame_times=std::fopen(path,"wx");
            if (!frame_times) throw std::runtime_error("Could not create new frame-time evidence");
            // Keep diagnostic disk writes out of a normal qualification run.
            // The bounded buffer holds over ten minutes and flushes on close.
            if(std::setvbuf(frame_times,frame_times_buffer.data(),_IOFBF,frame_times_buffer.size()))
                throw std::runtime_error("Could not buffer frame-time evidence");
            std::fprintf(frame_times,"frame,time_ns,present_call_ns,copy_readback_ns,main_cpu_cycles\n");
        }
        pump(true);
        if (!gcnllr::gpu_bridge::settle_framebuffer())
            throw std::runtime_error("Native framebuffer initialization did not settle");
        return 1;
    } catch (const std::exception& e) { fail(e.what());stop();return 0; }
}
int fifo(const uint8_t* bytes,uint32_t size) {
    Measure measurement(fifo_cost);
    if (!initialized || state.failed || (!bytes && size)) return 0;
    memory_epochs.clear();
    sink->memory_boundary();
    try {
        if (!frontend->write_fifo({bytes,size}) || !frontend->flush(sink.get()))
            throw std::runtime_error(frontend->last_error() ? frontend->last_error() : "Native FIFO resource validation failed");
        state.fifo_bytes+=size;
        return !state.failed;
    } catch (const std::exception& e) { fail(e.what());return 0; }
}
int drain() {
    if (!initialized || state.failed) return 0;
    memory_epochs.clear();
    sink->memory_boundary();
    try {
        if (!frontend->flush(sink.get()))
            throw std::runtime_error(frontend->last_error() ? frontend->last_error() : "Native FIFO resource validation failed");
        sink->core.flush_frame();
        flush_display_copies();
        return !state.failed;
    } catch (const std::exception& e) { fail(e.what());return 0; }
}
void status(GcnllrNativeGxStatus* output) {
    if (!output) return;
    if (initialized) pump();
    const auto& cache=aurora::gfx::gxcore::texture_cache_stats();
    state.texture_generation_hits=cache.generation_hits;state.texture_hashes=cache.hashed_lookups;
    *output=state;
}
int peek(uint32_t depth,uint16_t x,uint16_t y,uint32_t* value) {
    if (!value || !drain()) return 0;
    if (depth==2) return gcnllr::gpu_bridge::peek_scanout(x,y,value);
    return depth ? aurora_peek_z(x,y,value) : aurora_peek_argb(x,y,value);
}
int present(const uint8_t* yuy2,uint32_t width,uint32_t height,uint32_t stride) {
    Measure measurement(present_cost);
    if (!initialized || state.failed || !drain()) return 0;
    const auto start=Clock::now();
    try {
        if (!gcnllr::gpu_bridge::present(yuy2,width,height,stride))
            throw std::runtime_error("VI frame could not be presented");
        aurora::gfx::gxcore::note_frame_presented();
        ++state.presents;
        const auto now=Clock::now();
        if (frame_times) {
            uint64_t cycles{};
#ifdef _WIN32
            QueryThreadCycleTime(GetCurrentThread(),&cycles);
#endif
            std::fprintf(frame_times,"%llu,%llu,%llu,%llu,%llu\n",(unsigned long long)state.presents,
                (unsigned long long)std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count(),
                (unsigned long long)std::chrono::duration_cast<std::chrono::nanoseconds>(now-start).count(),
                (unsigned long long)state.readback_ns,(unsigned long long)cycles);
        }
        pump(true);return 1;
    } catch (const std::exception& e) {fail(e.what());return 0;}
}
const GcnllrNativeGxApi api={GCNLLR_NATIVE_GX_ABI,start,fifo,drain,status,peek,stop,present};
}
#ifdef _WIN32
#define GCNLLR_EXPORT __declspec(dllexport)
#else
#define GCNLLR_EXPORT __attribute__((visibility("default")))
#endif
extern "C" GCNLLR_EXPORT const GcnllrNativeGxApi* gcnllr_native_gx_get_api(uint32_t abi) {
    return abi==GCNLLR_NATIVE_GX_ABI ? &api : nullptr;
}
