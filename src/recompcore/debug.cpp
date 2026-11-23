/* SPDX-License-Identifier: MIT
 * Local, nonblocking diagnostics for the native machine. All guest access
 * runs on its owning thread; no remote thread races CPU/MEM1 or device state.
 * JSON parsing reuses the pinned RecompCore picojson dependency (BSD license).
 */
#include "gcnllr/memory_access.h"
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <io.h>
#include <fcntl.h>
#include <sys/stat.h>
using Socket=SOCKET;
static constexpr Socket invalid_socket=INVALID_SOCKET;
static void close_socket(Socket s) {closesocket(s);}
static bool again() {return WSAGetLastError()==WSAEWOULDBLOCK;}
static bool nonblocking(Socket s) {u_long one=1;return ioctlsocket(s,FIONBIO,&one)==0;}
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <unistd.h>
#include <fcntl.h>
#include <cerrno>
using Socket=int;
static constexpr Socket invalid_socket=-1;
static void close_socket(Socket s) {close(s);}
static bool again() {return errno==EAGAIN || errno==EWOULDBLOCK;}
static bool nonblocking(Socket s) {return fcntl(s,F_SETFL,fcntl(s,F_GETFL,0)|O_NONBLOCK)==0;}
#endif
#include "gcnllr/recompcore_debug.h"
#include <picojson.h>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>
using Object=picojson::object;
using Value=picojson::value;
namespace {
using Clock=std::chrono::steady_clock;
FILE* exclusive_file(const char* path) {
#ifdef _WIN32
    const int fd=_open(path,_O_CREAT|_O_EXCL|_O_WRONLY|_O_BINARY,_S_IREAD|_S_IWRITE);
    if(fd<0)return nullptr;
    FILE* file=_fdopen(fd,"wb");if(!file)_close(fd);return file;
#else
    const int fd=open(path,O_CREAT|O_EXCL|O_WRONLY,0600);
    if(fd<0)return nullptr;
    FILE* file=fdopen(fd,"wb");if(!file)close(fd);return file;
#endif
}
struct Client {Socket socket=invalid_socket;std::string input,output;size_t sent{};};
Value number(u64 n) {return Value(double(n));}
Value native_resume_counts(const uint64_t (&counts)[GCN_RESUME_EVENT_COUNT]) {
    static constexpr const char* keys[]={"thread_saves","rfi_interrupt","self_saved",
        "self_interrupt","after_fiber_switch","foreign_interrupt"};
    static_assert(std::size(keys)==GCN_RESUME_EVENT_COUNT);
    Object result;
    for(unsigned event=0;event<GCN_RESUME_EVENT_COUNT;event++)
        result[keys[event]]=number(counts[event]);
    return Value(result);
}
void close_client(Client& c) {if(c.socket!=invalid_socket)close_socket(c.socket);c=Client{};}
bool uint_field(const Object& o,const char* key,u32 limit,u32& result,bool required=true) {
    const auto it=o.find(key);if(it==o.end())return !required;
    if (!it->second.is<double>()) return false;
    const double value=it->second.get<double>();
    if (!std::isfinite(value) || value<0 || value>limit || std::floor(value)!=value) return false;
    result=u32(value);return true;
}
bool mouse_axis(const Object& fields,const char* key,double limit,float& result) {
    const auto item=fields.find(key);
    if(item==fields.end())return true;
    if(!item->second.is<double>())return false;
    const double value=item->second.get<double>();
    if(!std::isfinite(value) || std::abs(value)>limit)return false;
    result=static_cast<float>(value);
    return true;
}
const std::string* string_field(const Object& o,const char* key) {
    const auto it=o.find(key);return it!=o.end() && it->second.is<std::string>() ? &it->second.get<std::string>() : nullptr;
}
Object error(const char* text) {return {{"ok",Value(false)},{"error",Value(std::string(text))}};}
u8 channel(int n) {return u8(n<0 ? 0 : n>255 ? 255 : n);}
}
struct GcnNativeDebug {
    GcnNativeDebugConfig config{};
    Socket listener=invalid_socket;
    std::array<Client,4> clients;
    u16 port{};
    bool quit{},paused{},checkpoint{};
    u32 checkpoint_field{};
    struct ReplayInput { u32 tick,port; GcnllrPad pad; bool connected; };
    std::vector<ReplayInput> replay_inputs;
    size_t replay_next{};
    u32 replay_tick{},checkpoint_tick{};
    Clock::time_point next_poll{};
    ~GcnNativeDebug() {
        for(auto& c:clients) close_client(c);
        if(listener!=invalid_socket)close_socket(listener);
#ifdef _WIN32
        WSACleanup();
#endif
    }
    GcnNativeDebugState state() const {
        GcnNativeDebugState s{};if(config.state)config.state(config.user,&s);return s;
    }
    Object screenshot(const Object& request) {
        const auto* path=string_field(request,"path");u32 a,w,h,stride;
        if (!path || path->empty() || path->find('\0')!=std::string::npos || !config.xfb ||
            !config.xfb(config.user,&a,&w,&h,&stride)) return error("no current framebuffer or invalid path");
        const u32 offset=a&0x1FFFFFFFu;
        if (!w || (w&1) || w>1024 || !h || h>1024 || stride<w*2 ||
            offset>config.cpu->ram_size || u64(stride)*h>config.cpu->ram_size-offset) return error("invalid framebuffer bounds");
        for(u32 y=0;y<h;y++)if(!gcn_native_memory_prepare_pointer(config.cpu->ram,config.cpu->ram_size,
                config.cpu->ram+offset+y*stride,w*2,false))return error("framebuffer observation failed");
        FILE* file=exclusive_file(path->c_str());if(!file)return error("capture path exists or cannot be created");
        bool good=std::fprintf(file,"P6\n%u %u\n255\n",w,h)>0;
        std::vector<u8> rgb(size_t(w)*h*3);
        for(u32 y=0;y<h;y++)for(u32 x=0;x<w;x+=2) {
            const u8* p=config.cpu->ram+offset+y*stride+x*2;
            const int d=int(p[1])-128,e=int(p[3])-128;
            for(u32 k=0;k<2;k++) {
                const int c=int(p[k*2])-16;u8* out=rgb.data()+(size_t(y)*w+x+k)*3;
                out[0]=channel((298*c+409*e+128)>>8);
                out[1]=channel((298*c-100*d-208*e+128)>>8);
                out[2]=channel((298*c+516*d+128)>>8);
            }
        }
        good=good && std::fwrite(rgb.data(),1,rgb.size(),file)==rgb.size();
        if(std::fclose(file))good=false;
        if(!good)return error("capture write failed");
        auto s=state();return {{"ok",Value(true)},{"path",Value(*path)},{"format",Value(std::string("PPM"))},
            {"width",number(w)},{"height",number(h)},{"field",number(s.fields)},{"xfb_generation",number(s.xfb_generation)}};
    }
    Object command(const Object& r) {
        const auto* cmd=string_field(r,"cmd");if(!cmd)return error("missing cmd");
        if (*cmd=="save_state" || *cmd=="load_state") {
            const auto* path=string_field(r,"path");
            if (!paused || !config.state_file || !path || path->empty() || path->find('\0')!=std::string::npos)
                return error("state file requires a paused checkpoint-enabled play session and a path");
            if (!config.state_file(config.user,path->c_str(),*cmd=="load_state"))
                return error("state file operation failed");
            return {{"ok",Value(true)}};
        }
        if (*cmd=="request_present_capture") {
            if (!config.request_present || !config.request_present())
                return error("composed present capture unavailable");
            return {{"ok",Value(true)}};
        }
        if (*cmd=="take_present_capture") {
            const auto* path=string_field(r,"path");
            if (!path || path->empty() || path->find('\0')!=std::string::npos || !config.take_present)
                return error("invalid composed capture request");
            const u8* rgba=nullptr;u32 width=0,height=0;
            if (!config.take_present(&rgba,&width,&height))
                return {{"ok",Value(true)},{"pending",Value(true)}};
            if (!rgba || !width || !height || width>16384 || height>16384)
                return error("invalid composed frame bounds");
            FILE* file=exclusive_file(path->c_str());
            if (!file)return error("capture path exists or cannot be created");
            std::vector<u8> row(size_t(width)*3);
            bool good=std::fprintf(file,"P6\n%u %u\n255\n",width,height)>0;
            for (u32 y=0;good && y<height;++y) {
                for (u32 x=0;x<width;++x) {
                    std::memcpy(row.data()+size_t(x)*3,rgba+(size_t(y)*width+x)*4,3);
                }
                good=std::fwrite(row.data(),1,row.size(),file)==row.size();
            }
            if (std::fclose(file))good=false;
            if (!good)return error("capture write failed");
            return {{"ok",Value(true)},{"pending",Value(false)},
                    {"width",number(width)},{"height",number(height)}};
        }
        if(*cmd=="frame_costs") {
            const auto* ring=config.frame_cost;
            if(!ring)return error("frame costs unavailable");
            u32 first=0,limit=64;
            if(!uint_field(r,"first_field",UINT32_MAX,first,false) ||
               !uint_field(r,"limit",256,limit,false) || !limit)
                return error("invalid frame cost window");
            const u64 last=ring->last_field;
            const u64 oldest=!last ? 0 : last<GCN_FRAME_COST_CAPACITY ? 1 : last-GCN_FRAME_COST_CAPACITY+1;
            u64 begin=first ? first : last>=limit ? last-limit+1 : oldest;
            if(begin<oldest)begin=oldest;
            static const char* keys[]={"host_ns","guest_ns","device_ns","gx_ns","gx_drain_ns",
                "copy_ns","present_ns","audio_present_ns","debug_ns","pacing_ns","netplay_ns"};
            static_assert(sizeof(keys)/sizeof(*keys)==GCN_FRAME_PHASE_COUNT);
            picojson::array samples;
            for(u64 field=begin;field && field<=last && field-begin<limit;field++) {
                const auto& sample=ring->samples[field%GCN_FRAME_COST_CAPACITY];
                if(sample.field!=field)continue;
                Object row{{"field",number(field)},{"time_ns",number(sample.time_ns)},
                    {"xfb_generation",number(sample.xfb_generation)},
                    {"disc_io_ns",number(sample.disc_io_ns)},
                    {"audio_submit_ns",number(sample.work.audio_submit_ns)},
                    {"fifo_bytes",number(sample.work.fifo_bytes)},
                    {"draws",number(sample.work.draws)},{"display_copies",number(sample.work.display_copies)},
                    {"texture_copies",number(sample.work.texture_copies)},
                    {"resident_materializations",number(sample.work.resident_materializations)},
                    {"gx_readback_ns",number(sample.work.gx_readback_ns)},
                    {"sampled_resumes",number(sample.work.sampled_resumes)},
                    {"resume_sample_ns",number(sample.work.resume_sample_ns)},
                    {"native_resume",native_resume_counts(sample.work.native_resume)}};
                for(unsigned phase=0;phase<GCN_FRAME_PHASE_COUNT;phase++)
                    row[keys[phase]]=number(sample.phase_ns[phase]);
                samples.emplace_back(row);
            }
            // gx_readback_ns is renderer telemetry. It may overlap machine phases.
            return {{"ok",Value(true)},{"first_available",number(oldest)},
                    {"last_available",number(last)},{"samples",Value(samples)}};
        }
        if(*cmd=="replay_state")
            return {{"ok",Value(true)},{"active",Value(config.replay_ticks)},
                    {"tick",number(replay_tick)},{"paused",Value(paused)},
                    {"applied",number(replay_next)},{"queued",number(replay_inputs.size())}};
        CPUState* cpu=config.cpu;auto s=state();Object result{{"ok",Value(true)}};
        if(*cmd=="ping") {result["runtime"]=Value(std::string("gcnllr-recompcore"));result["protocol"]=number(1);result["cpu_abi"]=number(GXRUNTIME_CPU_ABI_VERSION);}
        else if(*cmd=="get_registers") {
            result["pc"]=number(cpu->pc);result["lr"]=number(cpu->lr);result["ctr"]=number(cpu->ctr);
            result["msr"]=number(cpu->msr);result["cr"]=number(cpu->cr);result["srr0"]=number(cpu->srr0);result["srr1"]=number(cpu->srr1);
            result["hid2"]=number(cpu->hid2);result["gqr0"]=number(cpu->gqr[0]);result["fpscr"]=number(cpu->fpscr);
            result["cycle_budget"]=picojson::value(double(cpu->cycle_budget));
            result["downcount"]=picojson::value(double(cpu->downcount));
            result["cycle_deadline_budget"]=picojson::value(double(cpu->cycle_deadline_budget));
            picojson::array regs;for(u32 v:cpu->gpr)regs.push_back(number(v));result["gpr"]=Value(regs);
        } else if(*cmd=="execution_state") {
            result["native_dispatches"]=number(s.dispatches);result["cycles"]=number(s.cycles);
            result["cpu_interpreter_instructions"]=number(0);result["native_misses"]=number(s.misses);
            result["unsupported_instructions"]=number(s.unsupported_instructions);result["unsupported_io"]=number(s.unsupported_io);
            result["failed"]=Value(bool(s.failed));result["pc"]=number(cpu->pc);result["fields"]=number(s.fields);
            result["paused"]=Value(paused);
            result["pi_cause"]=number(s.pi_cause);result["pi_mask"]=number(s.pi_mask);
            result["vi_interrupts"]=number(s.vi_interrupts);result["external_interrupts"]=number(s.external_interrupts);
            result["native_resume"]=native_resume_counts(s.native_resume);
            if(s.rollback_active) {
                result["rollback"]=Value(Object{{"tick",number(s.rollback_tick)},
                    {"confirmed",number(s.rollback_confirmed)},{"desyncs",number(s.rollback_desyncs)},
                    {"held",Value(s.rollback_held)}});
            }
            result["last_interrupt"]=number(s.last_interrupt);
            result["draws"]=number(s.draws);result["presents"]=number(s.presents);result["xfb_generation"]=number(s.xfb_generation);
            result["resident_copies"]=number(s.resident_copies);
            result["resident_materializations"]=number(s.resident_materializations);
            result["resident_scanouts"]=number(s.resident_scanouts);
            result["resident_textures"]=number(s.resident_textures);
            result["resident_texture_hits"]=number(s.resident_texture_hits);
            result["resident_texture_materializations"]=number(s.resident_texture_materializations);
            result["resident_texture_incompatible"]=number(s.resident_texture_incompatible);
        } else if(*cmd=="disc_state") {
            result["reads"]=number(s.disc_reads);
            result["last_offset"]=number(s.last_disc_offset);result["last_size"]=number(s.last_disc_size);
            result["fields"]=number(s.fields);
        } else if(*cmd=="present_state") {
            result["fields"]=number(s.fields);result["presents"]=number(s.presents);result["draws"]=number(s.draws);
            result["xfb_generation"]=number(s.xfb_generation);
            result["cp_status"]=number(s.cp_status);result["cp_control"]=number(s.cp_control);
            result["cp_distance"]=number(s.cp_distance);result["pe_control"]=number(s.pe_control);
            result["pe_finish"]=Value(bool(s.pe_finish));result["vi_di0"]=number(s.vi_di0);
            result["pe_finish_signals"]=number(s.pe_finish_signals);result["pe_finish_interrupts"]=number(s.pe_finish_interrupts);
            result["vi_halfline"]=number(s.vi_halfline);
            picojson::array regs;for(u16 v:s.vi_registers)regs.push_back(number(v));result["vi_registers"]=Value(regs);
        } else if(*cmd=="controller_state") {
            result["connected"]=number(s.connected_controllers);
            result["overridden"]=number(s.overridden_controllers);
        } else if(*cmd=="audio_state") {
            result["dsp_provider"]=Value(std::string(s.dsp_provider==1 ? "native-hle" : s.dsp_provider==2 ? "native-aot" : s.dsp_provider==3 ? "interpreter-development" : "absent"));
            result["dsp_provider_id"]=number(s.dsp_provider);
            result["control"]=number(s.dsp_control);result["pc"]=number(s.dsp_pc);
            result["mail_to_dsp_high"]=number(s.dsp_mail_to_high);result["mail_from_dsp_high"]=number(s.dsp_mail_from_high);
            result["dsp_native_updates"]=number(s.dsp_updates);result["audio_cpu_cycles"]=number(s.audio_cpu_cycles);
            result["dsp_cycle_budget"]=number(s.dsp_cycle_budget);
            result["dsp_native_instructions"]=number(s.dsp_native_instructions);
            result["dsp_interpreter_instructions"]=number(s.dsp_interpreter_instructions);
            result["dsp_native_misses"]=number(s.dsp_misses);result["dsp_native_bindings"]=number(s.dsp_bindings);
            result["mailbox_reads"]=number(s.dsp_mailbox_reads);result["mailbox_writes"]=number(s.dsp_mailbox_writes);
            result["aram_transfers"]=number(s.aram_transfers);result["dsp_failed"]=Value(bool(s.dsp_failed));
            result["pcm_frames"]=number(s.pcm_frames);result["producer_frames"]=number(s.audio.producer_frames);
            result["underrun_requests"]=number(s.audio.underrun_requests);result["missing_bytes"]=number(s.audio.missing_bytes);
            result["dropped_frames"]=number(s.audio.dropped_frames);result["stretched_pushes"]=number(s.audio.stretched_pushes);
            result["low_queue_pushes"]=number(s.audio.low_queue_pushes);result["sample_rate"]=number(s.audio.sample_rate);
            result["queued_bytes"]=number(s.audio.queued_bytes);result["playing"]=Value(bool(s.audio.playing));
            result["muted"]=Value(bool(s.audio.muted));result["failed"]=Value(bool(s.audio.failed || s.dsp_failed));
            result["output_failed"]=Value(bool(s.audio.failed));
            result["driver"]=Value(std::string(s.audio.driver));
        } else if(*cmd=="read_ram") {
            u32 address=0,length=0;
            if(!uint_field(r,"addr",UINT32_MAX,address) || !uint_field(r,"len",65536,length))return error("addr and len must be bounded integers");
            const u32 offset=address&0x1FFFFFFFu;
            if(offset>cpu->ram_size || length>cpu->ram_size-offset)return error("outside MEM1");
            if(!gcn_native_memory_prepare_pointer(cpu->ram,cpu->ram_size,cpu->ram+offset,length,false))
                return error("RAM observation failed");
            constexpr char hex[]="0123456789abcdef";std::string bytes;bytes.resize(size_t(length)*2);
            for(u32 i=0;i<length;i++){u8 v=cpu->ram[offset+i];bytes[i*2]=hex[v>>4];bytes[i*2+1]=hex[v&15];}
            result["data"]=Value(bytes);
        } else if(*cmd=="write_ram") {
            if(!paused || !config.write_ram)return error("paused RAM writes unavailable");
            const auto* hex=string_field(r,"hex");u32 address=0;
            if(!uint_field(r,"addr",UINT32_MAX,address) || !hex || hex->empty() ||
               hex->size()>4096 || hex->size()%2)return error("invalid RAM write");
            const u32 offset=address&0x1FFFFFFFu,length=u32(hex->size()/2);
            if(offset>cpu->ram_size || length>cpu->ram_size-offset)return error("outside MEM1");
            std::vector<u8> bytes(length);
            for(u32 i=0;i<length;i++) {
                const char* pair=hex->data()+2*i;unsigned value=0;
                const auto decoded=std::from_chars(pair,pair+2,value,16);
                if(decoded.ec!=std::errc{} || decoded.ptr!=pair+2)return error("invalid RAM write bytes");
                bytes[i]=u8(value);
            }
            if(!config.write_ram(config.user,offset,bytes.data(),length))return error("RAM write failed");
            result["wrote"]=number(length);
        } else if(*cmd=="netplay_hold") {
            u32 tick=0;
            if(!config.rollback_hold || !uint_field(r,"tick",UINT32_MAX,tick) ||
               !config.rollback_hold(config.user,tick))return error("netplay hold could not be set");
        } else if(*cmd=="fullscreen") {
            const auto enabled=r.find("enabled");
            if (!config.fullscreen || enabled==r.end() || !enabled->second.is<bool>() ||
                !config.fullscreen(enabled->second.get<bool>()))return error("fullscreen change failed");
        } else if(*cmd=="resize_window") {
            u32 width=0,height=0;
            if(!config.resize_window || !uint_field(r,"width",16384,width) ||
               !uint_field(r,"height",16384,height) || width<64 || height<64 ||
               !config.resize_window(config.user,width,height))return error("window resize failed");
        } else if(*cmd=="set_keyboard_mouse" || *cmd=="clear_keyboard_mouse") {
            u32 port=0;
            if(!config.keyboard_mouse || !uint_field(r,"port",3,port))
                return error("keyboard/mouse observation is unavailable");
            GcnllrKeyboardMouseInput input{};
            float visor=0;
            if(!mouse_axis(r,"yaw",3.2,input.yaw) || !mouse_axis(r,"pitch",3.2,input.pitch) ||
               !mouse_axis(r,"strafe",1,input.strafe) || !mouse_axis(r,"visor_step",1,visor) ||
               std::floor(visor)!=visor)
                return error("invalid keyboard/mouse input");
            input.visor_step=static_cast<int32_t>(visor);
            if(!config.keyboard_mouse(config.user,port,*cmd=="set_keyboard_mouse" ? &input : nullptr))
                return error("could not set keyboard/mouse input");
        } else if(*cmd=="clear_controller") {
            u32 port=0;
            if (!config.controller || !uint_field(r,"port",3,port) ||
                !config.controller(config.user,port,nullptr,false))
                return error("could not restore host input for controller port");
        } else if(*cmd=="set_input" || *cmd=="set_controller" || *cmd=="queue_replay_input") {
            const bool queued=*cmd=="queue_replay_input";
            const bool per_port=*cmd!="set_input";
            u32 buttons=0,x=128,y=128,cx=128,cy=128,l=0,rr=0;bool enabled=true;
            u32 port=0,connected=0;
            if (per_port) {
                if (!config.controller || !uint_field(r,"port",3,port) ||
                    !uint_field(r,"connected",1,connected)) return error("invalid controller port or presence");
            } else {
                auto en=r.find("enabled");
                if(en!=r.end()){if(!en->second.is<bool>())return error("enabled must be boolean");enabled=en->second.get<bool>();}
                if (!config.input) return error("input service unavailable");
            }
            if(!uint_field(r,"buttons",65535,buttons,false) ||
               !uint_field(r,"stick_x",255,x,false) || !uint_field(r,"stick_y",255,y,false) ||
               !uint_field(r,"substick_x",255,cx,false) || !uint_field(r,"substick_y",255,cy,false) ||
               !uint_field(r,"trigger_l",255,l,false) || !uint_field(r,"trigger_r",255,rr,false))return error("invalid controller state");
            GcnllrPad pad{buttons,u8(x),u8(y),u8(cx),u8(cy),u8(l),u8(rr)};
            if (queued) {
                u32 tick=0;
                if(!config.replay_ticks || !paused || !uint_field(r,"tick",UINT32_MAX,tick) ||
                   tick<=replay_tick || (!replay_inputs.empty() && tick<replay_inputs.back().tick) ||
                   replay_inputs.size()>=65536)
                    return error("queue replay inputs in future tick order while paused");
                replay_inputs.push_back({tick,port,pad,connected!=0});
            } else if (per_port) {
                if (!config.controller(config.user,port,&pad,connected!=0)) return error("controller input failed");
                result["port"]=number(port);result["connected"]=number(connected);
            } else {
                config.input(config.user,&pad,enabled);result["input_api"]=number(2);
            }
        } else if(*cmd=="screenshot")return screenshot(r);
        else if(*cmd=="insert_disc" || *cmd=="eject_disc") {
            const auto* path=string_field(r,"path");
            if(!config.disc || (*cmd=="insert_disc" && (!path || path->empty() || path->find('\0')!=std::string::npos)) ||
                !config.disc(config.user,*cmd=="eject_disc" ? nullptr:path->c_str()))return error("disc operation failed");
        } else if(*cmd=="checkpoint_field") {
            u32 field=0;if(!uint_field(r,"field",UINT32_MAX,field) || field<=s.fields)return error("field must be in the future");
            checkpoint=true;checkpoint_field=field;checkpoint_tick=0;paused=false;
        } else if(*cmd=="checkpoint_tick") {
            u32 tick=0;
            if(!config.replay_ticks || !uint_field(r,"tick",UINT32_MAX,tick) || tick<=replay_tick)
                return error("tick must be in the future");
            checkpoint_tick=tick;checkpoint=false;paused=false;
        } else if(*cmd=="pause")paused=true;
        else if(*cmd=="checkpoint_resume" || *cmd=="resume") {checkpoint=false;checkpoint_tick=0;paused=false;}
        else if(*cmd=="quit")quit=true;
        else return error("unsupported cmd");
        return result;
    }
    std::string request(const std::string& text) {
        Value parsed;std::string message=picojson::parse(parsed,text);
        if(!message.empty() || !parsed.is<Object>())return Value(error("invalid JSON object")).serialize()+"\n";
        const auto& r=parsed.get<Object>();Object response=command(r);
        auto id=r.find("id");if(id!=r.end())response["id"]=id->second;
        return Value(response).serialize()+"\n";
    }
};
extern "C" GcnNativeDebug* gcn_native_debug_start(const GcnNativeDebugConfig* config,u16 port) {
    if(!config || !config->cpu || !config->cpu->ram)return nullptr;
#ifdef _WIN32
    WSADATA data{};if(WSAStartup(MAKEWORD(2,2),&data))return nullptr;
#endif
    auto s=std::make_unique<GcnNativeDebug>();s->config=*config;
    s->listener=socket(AF_INET,SOCK_STREAM,0);if(s->listener==invalid_socket)return nullptr;
    sockaddr_in address{};address.sin_family=AF_INET;address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);address.sin_port=htons(port);
    if(bind(s->listener,reinterpret_cast<sockaddr*>(&address),sizeof(address)) || listen(s->listener,4) || !nonblocking(s->listener))return nullptr;
#ifdef _WIN32
    int length=sizeof(address);
#else
    socklen_t length=sizeof(address);
#endif
    if(getsockname(s->listener,reinterpret_cast<sockaddr*>(&address),&length))return nullptr;
    s->port=ntohs(address.sin_port);return s.release();
}
extern "C" u16 gcn_native_debug_port(const GcnNativeDebug* s) {return s ? s->port:0;}
extern "C" bool gcn_native_debug_quit(const GcnNativeDebug* s) {return s && s->quit;}
extern "C" bool gcn_native_debug_paused(const GcnNativeDebug* s) {return s && s->paused;}
extern "C" void gcn_native_debug_set_paused(GcnNativeDebug* s,bool paused) {if(s){s->paused=paused;s->checkpoint=false;s->checkpoint_tick=0;}}
extern "C" void gcn_native_debug_replay_tick(GcnNativeDebug* s) {
    if(!s || !s->config.replay_ticks)return;
    ++s->replay_tick;
    while(s->replay_next<s->replay_inputs.size() && s->replay_inputs[s->replay_next].tick==s->replay_tick) {
        const auto& input=s->replay_inputs[s->replay_next++];
        if(!s->config.controller(s->config.user,input.port,&input.pad,input.connected))s->quit=true;
    }
    if(s->checkpoint_tick==s->replay_tick) {
        s->paused=true;
        s->checkpoint_tick=0;
    }
}
extern "C" void gcn_native_debug_idle(void) {std::this_thread::sleep_for(std::chrono::milliseconds(1));}
extern "C" void gcn_native_debug_stop(GcnNativeDebug* s) {delete s;}
extern "C" void gcn_native_debug_pump(GcnNativeDebug* s) {
    if(!s)return;
    if(s->checkpoint && s->state().fields>=s->checkpoint_field) {s->paused=true;s->checkpoint=false;}
    const auto now=Clock::now();if(now<s->next_poll)return;s->next_poll=now+std::chrono::milliseconds(2);
    for(auto& c:s->clients)if(c.socket==invalid_socket) {
        Socket incoming=accept(s->listener,nullptr,nullptr);if(incoming==invalid_socket)break;
        if(!nonblocking(incoming)){close_socket(incoming);continue;}
#ifdef SO_NOSIGPIPE
        int one=1;setsockopt(incoming,SOL_SOCKET,SO_NOSIGPIPE,&one,sizeof(one));
#endif
        c.socket=incoming;
    }
    for(auto& c:s->clients) {
        if(c.socket==invalid_socket)continue;
        char bytes[4096];int n=recv(c.socket,bytes,sizeof(bytes),0);
        if(n>0)c.input.append(bytes,size_t(n));
        else if(n==0 || !again()){close_client(c);continue;}
        if(c.input.size()>8192 || c.output.size()>262144){close_client(c);continue;}
        unsigned count=0;
        for(size_t end;(end=c.input.find('\n'))!=std::string::npos && count++<8;) {
            c.output+=s->request(c.input.substr(0,end));c.input.erase(0,end+1);
        }
        if(c.sent<c.output.size()) {
#ifdef MSG_NOSIGNAL
            constexpr int flags=MSG_NOSIGNAL;
#else
            constexpr int flags=0;
#endif
            n=send(c.socket,c.output.data()+c.sent,int(c.output.size()-c.sent),flags);
            if(n>0)c.sent+=size_t(n);else if(n==0 || !again()){close_client(c);continue;}
            if(c.sent==c.output.size()){c.output.clear();c.sent=0;}
        }
    }
}
