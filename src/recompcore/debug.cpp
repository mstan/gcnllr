/* SPDX-License-Identifier: MIT
 * Local, nonblocking diagnostics for the native machine. All guest access
 * runs on its owning thread; no remote thread races CPU/MEM1 or device state.
 * JSON parsing reuses the pinned RecompCore picojson dependency (BSD license).
 */
#include "gcnllr/memory_access.h"
#include <gc_wii/exclusive_file.h>
#include <diagnostics_server.h>
#include <recomp_diagnostics/review_server.h>
#include <filesystem>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <io.h>
#include <fcntl.h>
#include <sys/stat.h>
#else
#include <unistd.h>
#include <fcntl.h>
#include <cerrno>
#endif
#include "gcnllr/recompcore_debug.h"
#include <gcnllr/hitch_ring.h>
#include "gcnllr/native_ui_view.h"
#include "link_events.h"
#include <picojson.h>
#include <algorithm>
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
Value number(u64 n) {return Value(double(n));}
// Only these hitch causes carry a GcnFallbackReason in their detail.
bool refusal_detail(u32 cause) {
    return cause==GCN_HITCH_REFUSAL || cause==GCN_HITCH_PIPELINE_WAIT;
}
Value field_timeline(const GcnFieldTimeline& timeline) {
    static constexpr const char* names[]={"display_copy","vi_irq","ai_irq","dsp_irq"};
    static_assert(std::size(names)==GCN_FIELD_MARK_KIND_COUNT);
    Object result{{"field_cycles",number(timeline.field_cycles)},
        {"field_time_ns",number(timeline.field_time_ns)},
        {"field_xfb_address",number(timeline.field_xfb_address)},
        {"field_xfb_generation",number(timeline.field_xfb_generation)},
        {"scanout_cycles",number(timeline.scanout_cycles)},
        {"scanout_time_ns",number(timeline.scanout_time_ns)},
        {"scanout_xfb_address",number(timeline.scanout_xfb_address)},
        {"scanout_xfb_generation",number(timeline.scanout_xfb_generation)},
        {"scanout_token",number(timeline.scanout_token)},
        {"scanout_display_copies",number(timeline.scanout_display_copies)},
        {"dropped_display_copies",number(timeline.dropped_display_copies)}};
    for(unsigned kind=0;kind<GCN_FIELD_MARK_KIND_COUNT;++kind) {
        const auto& group=timeline.marks[kind];
        picojson::array events;
        const auto kept=std::min<uint64_t>(group.count,GCN_FIELD_MARK_CAPACITY);
        for(uint64_t i=group.count-kept;i<group.count;++i) {
            const auto& mark=group.latest[i%GCN_FIELD_MARK_CAPACITY];
            events.emplace_back(Object{{"guest_cycles",number(mark.guest_cycles)},
                {"time_ns",number(mark.time_ns)},{"value",number(mark.value)}});
        }
        result[names[kind]]=Value(Object{{"count",number(group.count)},{"events",Value(events)}});
    }
    return Value(result);
}
// Nonzero per-field stage counters, named as in frame-costs.json "stage".
Value stage_counters(const GcnFrameStageCounters& stage) {
    static constexpr const char* names[]={
#define GCN_FRAME_COUNTER_NAME(name) #name,
        GCN_FRAME_STAGE_COUNTERS(GCN_FRAME_COUNTER_NAME)
#undef GCN_FRAME_COUNTER_NAME
    };
    static_assert(sizeof(names)/sizeof(*names)*sizeof(uint64_t)+2*GCN_HITCH_CAUSE_COUNT*sizeof(uint64_t)==
                  sizeof(GcnFrameStageCounters),"every stage counter is named");
    uint64_t values[sizeof(names)/sizeof(*names)];
    std::memcpy(values,&stage,sizeof(values));
    Object result;
    for(size_t i=0;i<std::size(names);++i)if(values[i])result[names[i]]=number(values[i]);
    for(u32 cause=0;cause<GCN_HITCH_CAUSE_COUNT;++cause) {
        if(!stage.spans[cause])continue;
        const std::string name=gcn_hitch_cause_name(cause);
        result["span_"+name+"_ns"]=number(stage.span_ns[cause]);
        result["span_"+name+"_count"]=number(stage.spans[cause]);
    }
    return Value(result);
}
Value link_event(const GcnLinkEvent& e) {
    Object row{{"sequence",number(e.sequence)},
        {"kind",Value(std::string(e.kind<GCN_LINK_EVENT_KIND_COUNT ? gcn_link_kind_names[e.kind] : "unknown"))},
        {"field",number(e.field)},{"guest_cycle",number(e.guest_cycle)}};
    if(e.kind==GCN_LINK_EVENT_TRANSFER || e.kind==GCN_LINK_EVENT_RUN) {
        row["gba_cycle"]=number(e.gba_cycle);row["gap_cycles"]=number(e.gap_cycles);
        row["command"]=number(e.command);row["tx"]=number(e.tx);row["rx"]=number(e.rx);
        row["phase_before"]=number(e.phase_before);row["phase_after"]=number(e.phase_after);
        row["rcnt_before"]=number(e.rcnt_before);row["rcnt_after"]=number(e.rcnt_after);
        row["joycnt_before"]=number(e.joycnt_before);row["joycnt_after"]=number(e.joycnt_after);
        row["joystat_before"]=number(e.joystat_before);row["joystat_after"]=number(e.joystat_after);
        row["ie"]=number(e.ie);row["if"]=number(e.if_reg);row["gba_pc"]=number(e.pc);
        row["gba_cpsr"]=number(e.cpsr);row["gba_halted"]=number(e.halted);
    }
    if(e.kind==GCN_LINK_EVENT_TRANSFER) {
        row["result"]=number(e.result);row["reason"]=Value(std::string(gcn_link_reason_name(e.reason)));
        row["kept"]=number(e.kept);
        picojson::array out,in;
        for(unsigned i=0;i<5;++i){out.push_back(number(e.out[i]));in.push_back(number(e.in[i]));}
        row["out"]=Value(out);row["in"]=Value(in);
    } else if(e.kind==GCN_LINK_EVENT_RUN) {
        row["run_count"]=number(e.run_count);row["run_last_field"]=number(e.run_last_field);
        row["run_last_cycle"]=number(e.run_last_cycle);row["run_max_gap"]=number(e.run_max_gap);
        row["run_commands"]=Value(Object{{"00",number(e.run_commands[0])},{"ff",number(e.run_commands[1])},
            {"14",number(e.run_commands[2])},{"15",number(e.run_commands[3])},{"other",number(e.run_commands[4])}});
    }
    return Value(row);
}
Value native_resume_counts(const uint64_t (&counts)[GCN_RESUME_EVENT_COUNT]) {
    static constexpr const char* keys[]={"thread_saves","rfi_interrupt","self_saved",
        "self_interrupt","after_fiber_switch","foreign_interrupt"};
    static_assert(std::size(keys)==GCN_RESUME_EVENT_COUNT);
    Object result;
    for(unsigned event=0;event<GCN_RESUME_EVENT_COUNT;event++)
        result[keys[event]]=number(counts[event]);
    return Value(result);
}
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
Value dev_counters(const GcnDevCounters& c,bool native_collected) {
    static constexpr const char* clocks[]={"service","read","write","gather","system","replay","shutdown","unused"};
    static_assert(std::size(clocks)==sizeof(GcnDevCounters::clock_commits)/sizeof(uint64_t));
    static constexpr const char* waits[]={"bail_interrupt","bail_ee_off","bail_not_thread","bail_ready_queue",
        "loop_ee_off","loop_ready_queue","done_resume","done_slots","done_deadline"};
    static_assert(std::size(waits)==GCN_FRAME_WAIT_OUTCOME_COUNT);
    Object clock,wait;
    for(unsigned i=0;i<std::size(clocks);++i)if(c.clock_commits[i])clock[clocks[i]]=number(c.clock_commits[i]);
    for(unsigned i=0;i<GCN_FRAME_WAIT_OUTCOME_COUNT;++i)wait[waits[i]]=number(c.frame_wait[i]);
    return Value(Object{{"native_instructions",native_collected ? number(c.native_instructions) : Value()},
        {"native_instructions_collected",Value(native_collected)},
        {"interpreted_instructions",number(c.interpreted_instructions)},
        {"dispatches",number(c.dispatches)},{"native_dispatches",number(c.native_dispatches)},
        {"misses",number(c.misses)},{"function_services",number(c.function_services)},
        {"scheduler_services",number(c.scheduler_services)},{"scheduler_credits",number(c.scheduler_credits)},
        {"enters",number(c.enters)},{"frame_slot_waits",number(c.frame_slot_waits)},
        {"timebase_waits",number(c.timebase_waits)},{"exceptions",number(c.exceptions)},
        {"continuations",number(c.continuations)},{"restarts",number(c.restarts)},
        {"fp_deliveries",number(c.fp_deliveries)},
        {"clock_commits",Value(clock)},{"frame_wait",Value(wait)}});
}
constexpr const char* exception_paths[]={"native-delivery","ri-clear-fallback","native-fallback",
    "interpreter","system-call"};
static_assert(std::size(exception_paths)==GCN_EXCEPTION_PATH_COUNT);
Value exception_event(const GcnExceptionEvent& e) {
    picojson::array entries;
    for(u32 i=0;i<e.entry_count && i<GCN_DEV_ENTRY_HISTORY;++i)entries.push_back(number(e.entries[i]));
    return Value(Object{{"serial",number(e.serial)},{"cycles",number(e.cycles)},{"field",number(e.field)},
        {"vector",number(e.vector)},{"pc",number(e.pc)},{"srr0",number(e.srr0)},{"srr1",number(e.srr1)},
        {"msr",number(e.msr)},{"r1",number(e.r1)},{"r3",number(e.r3)},{"lr",number(e.lr)},
        {"thread",number(e.thread)},{"context",number(e.context)},{"exception",number(e.exception)},
        {"path",Value(std::string(e.path<GCN_EXCEPTION_PATH_COUNT ? exception_paths[e.path]:"unknown"))},
        {"recent_entries",Value(entries)}});
}
Value miss_site(const GcnMissSite& m) {
    return Value(Object{{"site",number(m.site)},{"target",number(m.target)},{"reason",number(m.reason)},
        {"events",number(m.events)},{"instructions",number(m.instructions)}});
}
u8 channel(int n) {return u8(n<0 ? 0 : n>255 ? 255 : n);}
}
struct GcnNativeDebug {
    GcnNativeDebugConfig config{};
    DiagServer* server{};
    RecompReviewServer* review{};
    u16 port{};
    bool quit{},paused{},checkpoint{};
    u32 checkpoint_field{};
    struct ReplayInput { u32 tick,port; GcnllrPad pad; bool connected; };
    std::vector<ReplayInput> replay_inputs;
    size_t replay_next{};
    u32 replay_tick{},checkpoint_tick{};
    Clock::time_point next_poll{};
    ~GcnNativeDebug() {
        recomp_review_destroy(review);
        diag_server_destroy(server);
    }
    bool attach_review() {
        RecompReviewConfig cfg{};
        cfg.engine="gcnllr";
        cfg.build_json=R"({"purpose":"developer"})";
        cfg.prepare="none";
        cfg.restart="relaunch_owner_play";
        cfg.user=this;
        cfg.status=[](void* user,RecompReviewStatus* out) {
            auto& s=*static_cast<GcnNativeDebug*>(user);
            out->phase=s.paused?"paused":"running";
            out->scene="cold_start";
            out->paused=s.paused;
            out->frame=s.state().fields;
            // Readback resolves on a later present. Keep the most recent
            // composition available across Pause without advancing the game.
            if (!s.paused && s.config.request_present && s.config.take_present)
                s.config.request_present();
        };
        cfg.pause=[](void* user,char*,size_t) {
            gcn_native_debug_set_paused(static_cast<GcnNativeDebug*>(user),true);
            return true;
        };
        cfg.resume=[](void* user,char*,size_t) {
            gcn_native_debug_set_paused(static_cast<GcnNativeDebug*>(user),false);
            return true;
        };
        cfg.request_quit=[](void* user) {static_cast<GcnNativeDebug*>(user)->quit=true;};
        if (config.take_present && config.request_present) {
            cfg.capture_png=[](void* user,const char* path,const char*,char* reason,size_t size) {
                namespace fs=std::filesystem;
                auto& s=*static_cast<GcnNativeDebug*>(user);
                char folder[32768];
                try {
                    const auto file=fs::u8path(path);
                    if (recomp_review_environment("RECOMP_REVIEW_CAPTURE_DIR",folder,sizeof folder)!=1 ||
                        !fs::equivalent(file.parent_path(),fs::u8path(folder)) ||
                        file.extension()!=".png" || fs::symlink_status(file).type()!=fs::file_type::not_found) {
                        std::snprintf(reason,size,"Choose a new PNG in the review capture folder");
                        return false;
                    }
                } catch (const std::exception&) {
                    std::snprintf(reason,size,"Invalid review capture path");
                    return false;
                }
                const u8* rgba=nullptr;
                u32 w=0,h=0;
                if (!s.config.take_present(&rgba,&w,&h)) {
                    std::snprintf(reason,size,"No frame available yet. Resume gameplay before capturing.");
                    return false;
                }
                return recomp_review_write_png_rgba(path,w,h,rgba,size_t(w)*4,reason,size);
            };
        }
        char message[512]={};
        review=recomp_review_create_from_env(&cfg,message,sizeof message);
        if (*message) {
            std::fprintf(stderr,"[review] %s\n",message);
            return false;
        }
        // The panel sends resume automatically unless Pause on Start is set.
        if (review) paused=true;
        return true;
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
        FILE* file=gc_wii_fopen_new(path->c_str(),1);if(!file)return error("capture path exists or cannot be created");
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
        if(*cmd=="snapshot_save" || *cmd=="snapshot_load" || *cmd=="snapshot_release") {
            u32 slot=0;
            if(!paused || !config.snapshot || !uint_field(r,"slot",3,slot))
                return error("snapshot requires a paused input boundary and slot 0..3");
            if(!config.snapshot(config.user,slot,*cmd=="snapshot_load",*cmd=="snapshot_release"))
                return error("snapshot unavailable at this boundary or operation failed");
            return {{"ok",Value(true)},{"same_process",Value(true)}};
        }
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
            FILE* file=gc_wii_fopen_new(path->c_str(),1);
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
        if(*cmd=="hitches") {
            u32 after=0,limit=128;
            if(!uint_field(r,"after",UINT32_MAX,after,false) ||
               !uint_field(r,"limit",256,limit,false) || !limit)return error("invalid hitch window");
            std::array<GcnHitchEvent,256> captured{};
            const auto count=gcn_hitch_read(after,captured.data(),limit);
            picojson::array events,counters;
            for(u32 i=0;i<count;++i) {
                const auto& e=captured[i];char key[17];std::snprintf(key,sizeof(key),"%016llx",(unsigned long long)e.key);
                Object event{{"sequence",number(e.sequence)},{"field",number(e.field)},
                    {"present",number(e.present)},{"time_ns",number(e.time_ns)},{"duration_ns",number(e.duration_ns)},
                    {"cause",Value(gcn_hitch_cause_name(e.cause))},{"detail",number(e.detail)},{"key",Value(key)}};
                if(refusal_detail(e.cause) && e.detail)event["reason"]=Value(gcn_fallback_reason_name(e.detail));
                events.emplace_back(std::move(event));
            }
            for(u32 cause=0;cause<GCN_HITCH_CAUSE_COUNT;++cause)
                for(u32 detail=0;detail<GCN_HITCH_DETAIL_COUNT;++detail) {
                    const auto value=gcn_hitch_counter(cause,detail);if(!value)continue;
                    Object counter{{"cause",Value(gcn_hitch_cause_name(cause))},{"detail",number(detail)},
                        {"count",number(value)}};
                    // Same labelling as the core's exit dump (src/hitch_ring.cpp).
                    if(refusal_detail(cause))counter["reason"]=Value(gcn_fallback_reason_name(detail));
                    else if(cause==GCN_HITCH_FALLBACK_DRAW)
                        counter["specialized"]=Value(detail==GCN_FALLBACK_SPECIALIZED_UNSUPPORTED?"unsupported":"available");
                    counters.emplace_back(std::move(counter));
                }
            return {{"ok",Value(true)},{"written",number(gcn_hitch_written())},
                    {"events",Value(events)},{"counters",Value(counters)}};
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
            static_assert(sizeof(keys)/sizeof(*keys)==GCN_FRAME_TOP_PHASE_COUNT);
            static const char* split_keys[]={"host_ns","guest_cpu_ns","device_ns","gx_ns","gx_drain_ns",
                "copy_ns","present_aurora_ns","audio_present_ns","debug_ns","pacing_ns","netplay_ns",
                "link_ns","link_advance_ns","field_service_ns","handheld_advance_ns","handheld_draw_ns",
                "handheld_audio_ns"};
            static_assert(sizeof(split_keys)/sizeof(*split_keys)==GCN_FRAME_PHASE_COUNT);
            picojson::array samples;
            for(u64 field=begin;field && field<=last && field-begin<limit;field++) {
                const auto& sample=ring->samples[field%GCN_FRAME_COST_CAPACITY];
                if(sample.field!=field)continue;
                Object row{{"field",number(field)},{"time_ns",number(sample.time_ns)},
                    {"timeline",field_timeline(sample.timeline)},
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
                // Sub-phases fold into their parent so the eleven buckets
                // keep their meaning; "split" lists every phase unfolded.
                uint64_t top[GCN_FRAME_TOP_PHASE_COUNT]{};
                Object split;
                for(unsigned phase=0;phase<GCN_FRAME_PHASE_COUNT;phase++) {
                    top[gcn_frame_parent(GcnFramePhase(phase))]+=sample.phase_ns[phase];
                    split[split_keys[phase]]=number(sample.phase_ns[phase]);
                }
                for(unsigned phase=0;phase<GCN_FRAME_TOP_PHASE_COUNT;phase++)row[keys[phase]]=number(top[phase]);
                row["split"]=Value(split);
                row["stage"]=stage_counters(sample.work.stage);
                if(config.dev_rings && config.dev_rings->counters) {
                    const auto& counted=config.dev_rings->counters->samples[field%GCN_FRAME_COST_CAPACITY];
                    if(counted.field==field)row["counters"]=dev_counters(counted.delta,
                        config.dev_rings->native_instructions_collected!=0);
                }
                samples.emplace_back(row);
            }
            // gx_readback_ns is renderer telemetry. It may overlap machine phases.
            return {{"ok",Value(true)},{"first_available",number(oldest)},
                    {"last_available",number(last)},{"samples",Value(samples)}};
        }
        if(*cmd=="reader_card") {
            const auto* path=string_field(r,"path");
            if(!config.reader_card || !path || path->empty() || path->find('\0')!=std::string::npos ||
               !config.reader_card(config.user,path->c_str()))return error("cannot select card on hidden reader");
            return {{"ok",Value(true)}};
        }
        if(*cmd=="reader_scan" || *cmd=="reader_capture" || *cmd=="reader_state") {
            if(!config.reader || config.reader(config.user,0,nullptr)<0) return error("reader disconnected");
            if(*cmd=="reader_capture") {
                const auto* path=string_field(r,"path");
                if (!path) {
                    if(!config.reader(config.user,2,nullptr))return error("hidden reader unavailable");
                } else {
                    std::vector<u8> rgb(240*160*3);
                    if(!config.reader(config.user,2,rgb.data()))return error("reader frame pending");
                    FILE* file=gc_wii_fopen_new(path->c_str(),1);
                    if(!file)return error("capture already exists");
                    bool ok=std::fprintf(file,"P6\n240 160\n255\n")>0 &&
                        std::fwrite(rgb.data(),1,rgb.size(),file)==rgb.size();
                    if(std::fclose(file) || !ok)return error("capture failed");
                }
            } else if(*cmd=="reader_scan" && !config.reader(config.user,1,nullptr))
                return error("reader not requesting a strip");
            return {{"ok",Value(true)},{"ready_strip",number(config.reader(config.user,0,nullptr))}};
        }
        if(*cmd=="link_events") {
            // Query the always-on Joy Bus record: one port, events after a
            // sequence, plus its totals, failure episodes and pending window.
            const auto* links=config.link_events;
            if(!links)return error("link events unavailable");
            u32 port=0,after=0,limit=128;
            if(!uint_field(r,"port",GCN_LINK_PORTS-1,port,false) || !uint_field(r,"after",UINT32_MAX,after,false) ||
               !uint_field(r,"limit",1024,limit,false) || !limit || port>=links->ports)
                return error("invalid link event window");
            const auto& p=links->port[port];
            const u64 oldest=p.written>GCN_LINK_EVENT_CAPACITY ? p.written-GCN_LINK_EVENT_CAPACITY+1 : 1;
            picojson::array events,episodes,pending,reasons;
            for(u64 s=std::max<u64>(oldest,u64(after)+1);s<=p.written && events.size()<limit;++s)
                events.push_back(link_event(p.events[(s-1)%GCN_LINK_EVENT_CAPACITY]));
            const u64 first_episode=p.episode_count>GCN_LINK_EPISODE_CAPACITY ? p.episode_count-GCN_LINK_EPISODE_CAPACITY : 0;
            for(u64 i=first_episode;i<p.episode_count;++i) {
                const auto& ep=p.episodes[i%GCN_LINK_EPISODE_CAPACITY];
                episodes.push_back(Value(Object{{"first_sequence",number(ep.first_sequence)},
                    {"first_field",number(ep.first_field)},{"first_cycle",number(ep.first_cycle)},
                    {"last_field",number(ep.last_field)},{"last_cycle",number(ep.last_cycle)},
                    {"end_field",number(ep.end_field)},{"end_cycle",number(ep.end_cycle)},
                    {"failures",number(ep.failures)},{"norep_reads",number(ep.norep_reads)},
                    {"norep_clears",number(ep.norep_clears)},{"reasons",number(ep.reasons)},
                    {"first_reason",Value(std::string(gcn_link_reason_name(ep.first_reason)))},
                    {"first_command",number(ep.first_command)},{"phase",number(ep.phase)},
                    {"open",Value(ep.open!=0)}}));
            }
            if(p.run_open)pending.push_back(link_event(p.run));
            for(u32 i=0;i<p.recent_count;++i)
                pending.push_back(link_event(p.recent[(p.recent_next+GCN_LINK_RECENT-p.recent_count+i)%GCN_LINK_RECENT]));
            Object failure_reasons;
            for(u32 reason=0;reason<GCN_LINK_REASON_SLOTS;++reason)
                if(p.failure_reasons[reason])failure_reasons[gcn_link_reason_name(reason)]=number(p.failure_reasons[reason]);
            return {{"ok",Value(true)},{"port",number(port)},{"written",number(p.written)},
                {"first_available",number(p.written ? oldest : 0)},{"transfers",number(p.transfers)},
                {"failures",number(p.failures)},{"norep_latches",number(p.norep_latches)},
                {"norep_reads",number(p.norep_reads)},{"norep_clears",number(p.norep_clears)},
                {"longest_failure_run",number(p.longest_failure_run)},{"episode_count",number(p.episode_count)},
                {"failure_reasons",Value(failure_reasons)},{"episodes",Value(episodes)},
                {"events",Value(events)},{"pending",Value(pending)}};
        }
        if(*cmd=="exception_events") {
            const auto* rings=config.dev_rings;
            if(!rings || !rings->exceptions)return error("exception ring unavailable");
            u32 limit=64;bool rare=false;
            if(!uint_field(r,"limit",GCN_EXCEPTION_RING,limit,false) || !limit)return error("invalid exception window");
            const auto flag=r.find("rare");
            if(flag!=r.end()) {
                if(!flag->second.is<bool>())return error("rare must be boolean");
                rare=flag->second.get<bool>();
            }
            const auto& ring=*rings->exceptions;
            const u64 total=rare ? ring.rare_count:ring.count;
            const u64 capacity=rare ? GCN_EXCEPTION_RARE_RING:GCN_EXCEPTION_RING;
            const GcnExceptionEvent* events=rare ? ring.rare:ring.all;
            const u64 count=std::min<u64>({total,capacity,limit});
            picojson::array list,vectors;
            for(u64 i=total-count;i<total;++i)list.push_back(exception_event(events[i%capacity]));
            for(unsigned vector=0;vector<GCN_EXCEPTION_VECTORS;++vector) {
                Object paths;
                for(unsigned path=0;path<GCN_EXCEPTION_PATH_COUNT;++path)
                    if(ring.by_vector[vector][path])paths[exception_paths[path]]=number(ring.by_vector[vector][path]);
                if(!paths.empty())vectors.push_back(Value(Object{{"vector",number(vector<<8)},{"paths",Value(paths)}}));
            }
            return {{"ok",Value(true)},{"count",number(ring.count)},{"rare_count",number(ring.rare_count)},
                    {"by_vector",Value(vectors)},{"events",Value(list)}};
        }
        if(*cmd=="miss_sites") {
            const auto* rings=config.dev_rings;
            if(!rings || !rings->misses)return error("miss table unavailable");
            u32 limit=32;
            if(!uint_field(r,"limit",256,limit,false) || !limit)return error("invalid miss window");
            const auto& table=*rings->misses;
            std::vector<const GcnMissSite*> used;
            u64 events=table.overflow_events,instructions=table.overflow_instructions;
            for(const auto& slot:table.slots)if(slot.used) {
                used.push_back(&slot);events+=slot.events;instructions+=slot.instructions;
            }
            auto top=[&](auto key) {
                std::vector<const GcnMissSite*> order=used;
                std::stable_sort(order.begin(),order.end(),[&](auto* a,auto* b){return key(a)>key(b);});
                picojson::array list;
                for(size_t i=0;i<order.size() && i<limit;++i)list.push_back(miss_site(*order[i]));
                return Value(list);
            };
            return {{"ok",Value(true)},{"sites",number(table.used)},{"events",number(events)},
                    {"instructions",number(instructions)},{"overflow_events",number(table.overflow_events)},
                    {"overflow_instructions",number(table.overflow_instructions)},
                    {"by_instructions",top([](auto* s){return s->instructions;})},
                    {"by_events",top([](auto* s){return s->events;})}};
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
            result["input_tick"]=number(s.rollback_active ? s.rollback_tick:replay_tick);
            result["native_dispatches"]=number(s.dispatches);result["cycles"]=number(s.cycles);
            result["cpu_interpreter_instructions"]=number(s.cpu_interpreter_instructions);result["native_misses"]=number(s.misses);
            result["cpu_native_instructions"]=number(s.cpu_native_instructions);result["native_entries"]=number(s.native_entries);
            result["cpu_native_instructions_collected"]=Value(bool(s.cpu_native_instructions_collected));
            result["unsupported_instructions"]=number(s.unsupported_instructions);result["unsupported_io"]=number(s.unsupported_io);
            result["failed"]=Value(bool(s.failed));result["pc"]=number(cpu->pc);result["fields"]=number(s.fields);
            result["paused"]=Value(paused);
            result["pi_cause"]=number(s.pi_cause);result["pi_mask"]=number(s.pi_mask);
            result["vi_interrupts"]=number(s.vi_interrupts);result["external_interrupts"]=number(s.external_interrupts);
            result["native_resume"]=native_resume_counts(s.native_resume);
            picojson::array sdk_calls;for(u64 count:s.native_sdk_calls)sdk_calls.push_back(number(count));
            result["native_sdk_calls"]=Value(sdk_calls);
            if(s.rollback_active) {
                result["rollback"]=Value(Object{{"tick",number(s.rollback_tick)},
                    {"confirmed",number(s.rollback_confirmed)},{"desyncs",number(s.rollback_desyncs)},
                    {"loads",number(s.rollback_loads)},{"replay_ticks",number(s.rollback_replay_ticks)},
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
            result["pixel_aspect_640_480"]=Value(double(dr_native_ui_view_pixel_aspect(640,480)));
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
            if(s.handheld_count) {
                picojson::array devices;
                for(unsigned i=0;i<s.handheld_count;++i) {
                    const auto& h=s.handheld[i];
                    devices.emplace_back(Object{{"port",number(h.port)},{"phase",number(h.phase)},{"received",number(h.received)},
                        {"frames",number(h.frames)},{"transfers",number(h.transfers)},{"pc",number(h.pc)},
                        {"buttons",number(h.buttons)},{"command",number(h.command)},{"failures",number(h.failures)}});
                }
                result["handhelds"]=Value(devices);
            }
        } else if(*cmd=="audio_state") {
            result["fields"]=number(s.fields);
            result["input_tick"]=number(s.rollback_active ? s.rollback_tick:replay_tick);
            result["sample_time_ns"]=number(std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count());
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
            if (r.find("lock_on")!=r.end() && !uint_field(r,"lock_on",1,input.lock_on))
                return error("invalid mouse aim modifier");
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
    auto s=std::make_unique<GcnNativeDebug>();s->config=*config;
    s->server=diag_server_create(port);
    if(!s->server || !diag_server_client_limit(s->server,4) ||
       !diag_server_protocol(s->server,8192,2*1024*1024,nullptr,nullptr) ||
       !diag_server_raw_handler(s->server,[](void* user,DiagServer* server,const char* text) {
           auto* owner=static_cast<GcnNativeDebug*>(user);
           const std::string response=owner->request(text);
           diag_server_write(server,response.data(),response.size());
       },s.get()))return nullptr;
    if (!s->attach_review()) return nullptr;
    s->port=diag_server_port(s->server);return s.release();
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
    if(!diag_server_poll(s->server))s->quit=true;
    if(s->review)recomp_review_poll(s->review);
}
