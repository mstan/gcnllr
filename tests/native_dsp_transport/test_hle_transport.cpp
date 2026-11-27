// SPDX-License-Identifier: MIT
// Transport fixture only: the real hle_engine.cpp calls this recording C stub.
// No DSP program, firmware, microcode, mixer or mailbox hardware executes here.
#include "gcnllr/native_dsp.h"
#include "dsp_adapter_c.h"
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <vector>

#define REQUIRE(expr) do { if (!(expr)) { \
    std::fprintf(stderr,"transport assertion line %d: %s\n",__LINE__,#expr); \
    std::exit(1); } } while (0)

struct BluewakeDspAdapter {
    // Publication and status are deliberately independent: protocol payload
    // bit 31 must not become a synthetic hardware busy bit at this boundary.
    std::vector<uint32_t> published;
    uint32_t cpu_image{};
    std::deque<uint32_t> dsp_queue;
    unsigned cpu_peeks{},dsp_peeks{},dsp_pops{},run_calls{};
    uint16_t control{};
};
static BluewakeDspAdapter* live;
static unsigned creates,destroys;

extern "C" BluewakeDspAdapter* bluewake_dsp_adapter_create_hle(
    void* user,BluewakeDspGuestPointerFn pointer,uint8_t* aram,uint32_t size,
    BluewakeDspTimebaseFn timebase,BluewakeDspInterruptFn interrupt) {
    REQUIRE(!live && user && pointer && aram && size==0x1000000u && timebase && interrupt);
    live=new BluewakeDspAdapter;
    ++creates;
    return live;
}
extern "C" BluewakeDspAdapter* bluewake_dsp_adapter_create_hle_console(
    void* user,BluewakeDspGuestPointerFn pointer,uint8_t* aram,uint32_t size,
    BluewakeDspTimebaseFn timebase,BluewakeDspInterruptFn interrupt,int wii,
    BluewakeDspGuestPointerFn read_pointer,const uint8_t* coefficients,uint32_t coefficient_size) {
    REQUIRE(!wii && read_pointer && !coefficients && !coefficient_size);
    return bluewake_dsp_adapter_create_hle(user,pointer,aram,size,timebase,interrupt);
}
struct RecordingState {uint32_t magic,cpu_image;uint16_t control,reserved;};
extern "C" size_t bluewake_dsp_adapter_save_state(const BluewakeDspAdapter* a,uint8_t** bytes) {
    REQUIRE(a==live && bytes);
    const RecordingState saved{0x53505344u,a->cpu_image,a->control,0};
    *bytes=static_cast<uint8_t*>(std::malloc(sizeof saved));REQUIRE(*bytes);
    std::memcpy(*bytes,&saved,sizeof saved);return sizeof saved;
}
extern "C" int bluewake_dsp_adapter_load_state(BluewakeDspAdapter* a,const uint8_t* bytes,size_t size) {
    REQUIRE(a==live);
    if(!bytes || size!=sizeof(RecordingState))return 0;
    RecordingState saved;std::memcpy(&saved,bytes,sizeof saved);
    if(saved.magic!=0x53505344u)return 0;
    a->cpu_image=saved.cpu_image;a->control=saved.control;
    return 1;
}
extern "C" int bluewake_dsp_adapter_is_hle(const BluewakeDspAdapter* a) {
    return a && a==live;
}
extern "C" void bluewake_dsp_adapter_destroy(BluewakeDspAdapter* a) {
    if (!a) return;
    REQUIRE(a==live);
    delete a;
    live=nullptr;
    ++destroys;
}
extern "C" int bluewake_dsp_adapter_update_pending(const BluewakeDspAdapter* a) {
    return a != nullptr;
}
extern "C" int bluewake_dsp_adapter_run_cycles(BluewakeDspAdapter* a,int cycles) {
    REQUIRE(a==live && cycles>0);
    ++a->run_calls;
    return cycles;
}
extern "C" void bluewake_dsp_adapter_write_control(BluewakeDspAdapter* a,uint16_t value) {
    REQUIRE(a==live);a->control=value;
}
extern "C" uint16_t bluewake_dsp_adapter_read_control(BluewakeDspAdapter* a) {
    REQUIRE(a==live);return a->control;
}
extern "C" void bluewake_dsp_adapter_write_cpu_mailbox(BluewakeDspAdapter* a,uint32_t value) {
    REQUIRE(a==live);
    a->published.push_back(value);
    // Pinned DSPHLE delivers the *raw* whole mail, then clears bit 31 in
    // its readback image after synchronous HandleMail. Do not synthesize an
    // echo or a reply here: ROM-specific status reconstruction is out of scope.
    a->cpu_image=value&0x7fffffffu;
}
extern "C" uint32_t bluewake_dsp_adapter_peek_cpu_mailbox(const BluewakeDspAdapter* a) {
    REQUIRE(a==live);++live->cpu_peeks;return a->cpu_image;
}
extern "C" uint32_t bluewake_dsp_adapter_peek_dsp_mailbox(const BluewakeDspAdapter* a) {
    REQUIRE(a==live);++live->dsp_peeks;
    return a->dsp_queue.empty()?0:(a->dsp_queue.front()&0xffff0000u);
}
extern "C" uint16_t bluewake_dsp_adapter_read_dsp_mailbox_low(BluewakeDspAdapter* a) {
    REQUIRE(a==live && !a->dsp_queue.empty());
    const uint16_t value=uint16_t(a->dsp_queue.front());
    a->dsp_queue.pop_front();++a->dsp_pops;return value;
}

struct Callbacks {unsigned prepare{},written{},timebase{},interrupt{};};
static bool prepare(void* u,uint32_t,uint32_t,bool) {
    ++static_cast<Callbacks*>(u)->prepare;return true;
}
static bool written(void* u,uint32_t,uint32_t) {
    ++static_cast<Callbacks*>(u)->written;return true;
}
static uint64_t timebase(void* u) {
    ++static_cast<Callbacks*>(u)->timebase;return 100;
}
static void interrupt(void* u) {++static_cast<Callbacks*>(u)->interrupt;}
static uint16_t read(GcnDspEngine* e,bool cpu,bool low) {
    uint16_t value=0xa55a;
    REQUIRE(gcn_dsp_engine_read_mail(e,cpu,low,&value));return value;
}
static void require_payload(uint32_t actual,uint32_t expected) {
    if (actual!=expected) {
        std::fprintf(stderr,"raw payload mismatch: expected %08x actual %08x\n",
                     unsigned(expected),unsigned(actual));
        std::exit(1);
    }
}

int main() {
    std::array<uint8_t,4096> mem1{};
    std::vector<uint8_t> aram(0x1000000u);
    Callbacks callbacks{};
    GcnDspEngineConfig config{};
    config.mem1=mem1.data();config.mem1_size=uint32_t(mem1.size());
    config.aram=aram.data();config.aram_size=uint32_t(aram.size());
    config.user=&callbacks;config.prepare=prepare;config.written=written;
    config.timebase=timebase;config.interrupt=interrupt;
    GcnDspEngine* e=gcn_dsp_engine_create(&config);
    REQUIRE(e && live && creates==1 && !gcn_dsp_engine_create(&config));
    // Before any partial high write, the adapter supplies the full high image.
    live->cpu_image=0x92345678u;
    REQUIRE(read(e,true,false)==0x9234 && read(e,true,true)==0x5678);
    REQUIRE(gcn_dsp_engine_peek_mail_high(e,true)==0x9234);
    REQUIRE(live->published.empty());

    // Includes actual zero JAudio synchronization, small commands and raw
    // high-bit payloads. Test zero first so old glue fails for the title's
    // demonstrated protocol corruption, rather than a subsequent side effect.
    constexpr std::array<uint32_t,8> payloads{
        0x00000000u,0x00000005u,0x12345678u,0x92345678u,
        0x80000000u,0xffffffffu,0x80f3a001u,0x7fff0000u};
    for (uint32_t payload:payloads) {
        const size_t before=live->published.size();
        const uint16_t high=uint16_t(payload>>16);
        live->cpu_image=0;
        REQUIRE(gcn_dsp_engine_write_mail(e,false,high));
        REQUIRE(live->published.size()==before && live->dsp_queue.empty());
        REQUIRE(read(e,true,false)==uint16_t(high&0x7fffu));
        REQUIRE(gcn_dsp_engine_peek_mail_high(e,true)==uint16_t(high&0x7fffu));
        REQUIRE(gcn_dsp_engine_write_mail(e,true,uint16_t(payload)));
        REQUIRE(live->published.size()==before+1);
        require_payload(live->published.back(),payload);
        // The stub models the donor's post-delivery status, independently
        // retaining every raw published bit in the recording above.
        REQUIRE(read(e,true,false)==uint16_t(high&0x7fffu));
        REQUIRE(read(e,true,true)==uint16_t(payload));
        REQUIRE(read(e,true,true)==uint16_t(payload));
        REQUIRE(live->published.size()==before+1 && live->dsp_queue.empty());
    }

    // Last high write wins; a low-only subsequent publication reuses that
    // raw high, including bit 31. Reads must not modify the stored payload.
    const size_t before=live->published.size();
    REQUIRE(gcn_dsp_engine_write_mail(e,false,0x1111));
    REQUIRE(gcn_dsp_engine_write_mail(e,false,0x9234));
    REQUIRE(live->published.size()==before);
    for (bool busy:{false,true,false}) {
        live->cpu_image=(busy?0x80000000u:0u)|0x0666abcdu;
        const uint16_t expected=uint16_t(0x1234u|(busy?0x8000u:0u));
        REQUIRE(read(e,true,false)==expected);
        REQUIRE(gcn_dsp_engine_peek_mail_high(e,true)==expected);
        REQUIRE(read(e,true,true)==0xabcd);
        REQUIRE(live->published.size()==before && live->dsp_pops==0);
    }
    REQUIRE(gcn_dsp_engine_write_mail(e,true,0x5678));
    require_payload(live->published.back(),0x92345678u);
    REQUIRE(gcn_dsp_engine_write_mail(e,true,0xbeef));
    require_payload(live->published.back(),0x9234beefu);
    REQUIRE(live->published.size()==before+2);

    // Non-consuming high observation and one consuming DSP low read. These
    // externally injected queue values do not claim DSP-generated replies.
    live->dsp_queue={0x8071feedu,0x92345678u};
    REQUIRE(read(e,false,false)==0x8071);
    REQUIRE(gcn_dsp_engine_peek_mail_high(e,false)==0x8071);
    REQUIRE(read(e,false,false)==0x8071);
    REQUIRE(live->dsp_pops==0 && live->dsp_queue.size()==2);
    REQUIRE(read(e,false,true)==0xfeed);
    REQUIRE(live->dsp_pops==1 && live->dsp_queue.size()==1);
    REQUIRE(gcn_dsp_engine_peek_mail_high(e,false)==0x9234);
    REQUIRE(read(e,false,true)==0x5678 && live->dsp_queue.empty());
    REQUIRE(gcn_dsp_engine_peek_mail_high(e,false)==0);

    // Exercise the real wrapper's current-build snapshot with a partial CPU
    // mail and donor control state. No old-build state compatibility is used.
    REQUIRE(gcn_dsp_engine_write_mail(e,false,0x9234));
    REQUIRE(gcn_dsp_engine_write_control(e,0x0800));
    uint8_t* snapshot=nullptr;size_t snapshot_size=0;
    REQUIRE(gcn_dsp_engine_capture(e,&snapshot,&snapshot_size) && snapshot && snapshot_size);
    REQUIRE(gcn_dsp_engine_write_mail(e,false,0x4567));
    REQUIRE(gcn_dsp_engine_write_control(e,0x0000));
    REQUIRE(gcn_dsp_engine_restore(e,snapshot,snapshot_size));
    REQUIRE((gcn_dsp_engine_peek_mail_high(e,true)&0x7fff)==0x1234);
    uint16_t control=0;REQUIRE(gcn_dsp_engine_read_control(e,&control) && control==0x0800);
    REQUIRE(!gcn_dsp_engine_restore(e,snapshot,snapshot_size-1));
    REQUIRE((gcn_dsp_engine_peek_mail_high(e,true)&0x7fff)==0x1234);
    std::free(snapshot);
    REQUIRE(gcn_dsp_engine_update_pending(e));

    const auto stats=gcn_dsp_engine_stats(e);
    REQUIRE(stats.provider==1 && !stats.failed && stats.native_instructions==0 &&
            stats.interpreter_instructions==0 && stats.misses==0 && stats.bindings==0);
    REQUIRE(live->run_calls==0 && callbacks.prepare==0 && callbacks.written==0 &&
            callbacks.timebase==0 && callbacks.interrupt==0);
    gcn_dsp_engine_destroy(e);
    REQUIRE(!live && destroys==1);

    // A fresh wrapper has no stale partial high half from the prior owner.
    e=gcn_dsp_engine_create(&config);
    REQUIRE(e && creates==2 && live->published.empty());
    REQUIRE(gcn_dsp_engine_write_mail(e,true,5));
    REQUIRE(live->published.size()==1);require_payload(live->published[0],5);
    gcn_dsp_engine_destroy(e);
    REQUIRE(!live && creates==destroys);
    std::puts("HLE transport fixture passed: exact raw payloads, partial publication, status and lifetime");
    return 0;
}
