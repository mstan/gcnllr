// SPDX-License-Identifier: MIT
// Gameplay Diagnostics session recorder and playback; see session_replay.h.
// Ported from snesrecomp runner/src/diagnostics/replay_session.c (record
// grammar, line-by-line identity check, FIRST DIVERGENCE report, exit 2) onto
// the shared recomp-diagnostics-core ReplayWriter. GameCube differences: one
// power-on recording per session (no checkpoints), inputs only on change at
// guest-defined admission points, a per-field digest with rotating memory
// slices, recorded console media and host-derived view values.
#include "session_replay.h"
#include <recomp_diagnostics/replay_writer.hpp>
#define XXH_INLINE_ALL
#include <xxhash.h>
#include <zlib.h>
#include <algorithm>
#include <cctype>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

namespace {
#ifdef _WIN32
// The shared replay writer starts one private worker in create(). Sample
// only this process, once either side of creation. Skip ambiguous starts.
static std::vector<DWORD> process_threads() {
    using Next=LONG (NTAPI*)(HANDLE,HANDLE,ACCESS_MASK,ULONG,ULONG,HANDLE*);
    const auto next=reinterpret_cast<Next>(GetProcAddress(GetModuleHandleW(L"ntdll.dll"),"NtGetNextThread"));
    std::vector<DWORD> ids;
    if(!next)return ids;
    HANDLE last=nullptr,thread=nullptr;
    while(next(GetCurrentProcess(),last,THREAD_QUERY_LIMITED_INFORMATION,0,0,&thread)>=0) {
        if(last)CloseHandle(last);
        ids.push_back(GetThreadId(thread));
        last=thread;
    }
    if(last)CloseHandle(last);
    return ids;
}
struct WriterClock {
    HANDLE worker{};
    void bind(const std::vector<DWORD>& before) {
        if(worker)CloseHandle(worker);
        worker=nullptr;
        if(before.empty())return;
        DWORD id=0;
        for(auto tid:process_threads())if(std::find(before.begin(),before.end(),tid)==before.end()) {
            if(id)return;
            id=tid;
        }
        if(id)worker=OpenThread(THREAD_QUERY_LIMITED_INFORMATION,FALSE,id);
    }
    ~WriterClock(){if(worker)CloseHandle(worker);}
} writer_clock;
#endif
using recomp::diagnostics::ReplayWriter;
namespace fs = std::filesystem;

constexpr uint64_t kDefaultCap = 256ull * 1024 * 1024;
constexpr size_t kSlice = 512u * 1024u;  // MEM1 every 48 fields, ARAM every 32
constexpr size_t kBlock = 1024u * 1024u; // divergence report granularity
constexpr size_t kLine = 1024;

fs::path from_utf8(const std::string& text) {
#if defined(__cpp_char8_t)
    return fs::path(std::u8string(text.begin(), text.end()));
#else
    return fs::u8path(text);
#endif
}
std::string utf8(const fs::path& path) {
    const auto text = path.u8string();
    return std::string(text.begin(), text.end());
}
// Paths are UTF-8. On Windows a path that is not valid UTF-8 (an ANSI
// command line, as the runtime's own disc mount reads it) opens through the
// narrow API instead, so the session sees the same file the runtime opened.
std::FILE* open_file(const std::string& path, const char* mode) {
#ifdef _WIN32
    std::FILE* f = nullptr;
    try {
        const std::wstring wide(mode, mode + std::strlen(mode));
        f = _wfopen(from_utf8(path).c_str(), wide.c_str());
    } catch (...) { f = nullptr; }
    if (!f && std::any_of(path.begin(), path.end(), [](char c) { return uint8_t(c) >= 0x80; }))
        f = std::fopen(path.c_str(), mode);
    return f;
#else
    return std::fopen(path.c_str(), mode);
#endif
}
// Replaces `to` with `from` in one step (MoveFileEx on Windows).
bool replace_file(const std::string& from, const std::string& to) {
#ifdef _WIN32
    try {
        return MoveFileExW(from_utf8(from).c_str(), from_utf8(to).c_str(),
                           MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
    } catch (...) { return false; }
#else
    return std::rename(from.c_str(), to.c_str()) == 0;
#endif
}
int seek_file(std::FILE* f, uint64_t offset) {
#ifdef _WIN32
    return _fseeki64(f, (long long)offset, SEEK_SET);
#else
    return fseeko(f, (off_t)offset, SEEK_SET);
#endif
}
uint64_t now_ns() {
    return uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}

// ── SHA-256 (disc identity; FIPS 180-4) ──────────────────────────────────
struct Sha256 {
    uint32_t h[8] = {0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,
                     0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u};
    uint8_t block[64]; size_t used = 0; uint64_t bits = 0;
    static uint32_t r(uint32_t v, int n) { return (v >> n) | (v << (32 - n)); }
    void compress(const uint8_t* p) {
        static const uint32_t k[64] = {
            0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
            0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
            0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
            0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
            0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
            0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
            0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
            0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};
        uint32_t w[64];
        for (int i = 0; i < 16; ++i)
            w[i] = uint32_t(p[i*4]) << 24 | uint32_t(p[i*4+1]) << 16 | uint32_t(p[i*4+2]) << 8 | p[i*4+3];
        for (int i = 16; i < 64; ++i)
            w[i] = w[i-16] + (r(w[i-15],7) ^ r(w[i-15],18) ^ (w[i-15] >> 3)) + w[i-7] +
                   (r(w[i-2],17) ^ r(w[i-2],19) ^ (w[i-2] >> 10));
        uint32_t a=h[0],b=h[1],c=h[2],d=h[3],e=h[4],f=h[5],g=h[6],hh=h[7];
        for (int i = 0; i < 64; ++i) {
            const uint32_t t1 = hh + (r(e,6) ^ r(e,11) ^ r(e,25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
            const uint32_t t2 = (r(a,2) ^ r(a,13) ^ r(a,22)) + ((a & b) ^ (a & c) ^ (b & c));
            hh=g; g=f; f=e; e=d+t1; d=c; c=b; b=a; a=t1+t2;
        }
        h[0]+=a; h[1]+=b; h[2]+=c; h[3]+=d; h[4]+=e; h[5]+=f; h[6]+=g; h[7]+=hh;
    }
    void update(const uint8_t* p, size_t n) {
        bits += uint64_t(n) * 8;
        while (n) {
            const size_t take = std::min(n, sizeof(block) - used);
            std::memcpy(block + used, p, take); used += take; p += take; n -= take;
            if (used == 64) { compress(block); used = 0; }
        }
    }
    std::string hex() {
        const uint64_t total = bits;
        const uint8_t one = 0x80, zero = 0;
        update(&one, 1);
        while (used != 56) update(&zero, 1);
        uint8_t length[8];
        for (int i = 0; i < 8; ++i) length[i] = uint8_t(total >> (56 - 8 * i));
        update(length, 8);
        char out[65];
        for (int i = 0; i < 8; ++i) std::snprintf(out + i * 8, 9, "%08x", h[i]);
        return out;
    }
};
bool sha256_file(const std::string& path, const std::atomic<bool>* cancel, std::string& out) {
    std::FILE* f = open_file(path, "rb");
    if (!f) return false;
    std::vector<uint8_t> buffer(1u << 20);
    Sha256 sha;
    size_t n;
    while ((n = std::fread(buffer.data(), 1, buffer.size(), f)) != 0) {
        if (cancel && cancel->load(std::memory_order_relaxed)) { std::fclose(f); return false; }
        sha.update(buffer.data(), n);
    }
    const bool ok = !std::ferror(f);
    std::fclose(f);
    if (ok) out = sha.hex();
    return ok;
}

// ── Formatting ───────────────────────────────────────────────────────────
void pad_hex(char* out, const GcnSessionPad& p) {
    std::snprintf(out, 17, "%04x%02x%02x%02x%02x%02x%02x", p.buttons, p.stick_x, p.stick_y,
                  p.substick_x, p.substick_y, p.trigger_l, p.trigger_r);
}
bool pad_parse(const char* text, GcnSessionPad& p) {
    unsigned b, v[6];
    if (std::strlen(text) != 16 ||
        std::sscanf(text, "%4x%2x%2x%2x%2x%2x%2x", &b, &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 7)
        return false;
    p.buttons = uint16_t(b);
    p.stick_x = uint8_t(v[0]); p.stick_y = uint8_t(v[1]);
    p.substick_x = uint8_t(v[2]); p.substick_y = uint8_t(v[3]);
    p.trigger_l = uint8_t(v[4]); p.trigger_r = uint8_t(v[5]);
    return true;
}
bool same_input(const GcnSessionInput& a, const GcnSessionInput& b) {
    if (a.connected != b.connected) return false;
    for (unsigned i = 0; i < GCN_SESSION_PORTS; ++i) {
        const GcnSessionPad &x = a.port[i], &y = b.port[i];
        if (x.buttons != y.buttons || x.stick_x != y.stick_x || x.stick_y != y.stick_y ||
            x.substick_x != y.substick_x || x.substick_y != y.substick_y ||
            x.trigger_l != y.trigger_l || x.trigger_r != y.trigger_r) return false;
    }
    return true;
}
uint32_t float_bits(float v) { uint32_t b; std::memcpy(&b, &v, 4); return b; }
float bits_float(uint32_t b) { float v; std::memcpy(&v, &b, 4); return v; }
bool same_mouse(bool pa, const GcnSessionMouse& a, bool pb, const GcnSessionMouse& b) {
    return pa == pb && (!pa || (float_bits(a.yaw) == float_bits(b.yaw) &&
        float_bits(a.pitch) == float_bits(b.pitch) && float_bits(a.strafe) == float_bits(b.strafe) &&
        a.visor_step == b.visor_step && a.lock_on == b.lock_on));
}
uint64_t region_hash(const GcnSessionRegion& r, size_t offset, size_t size) {
    if (!r.data || offset >= r.size) return XXH3_64bits(nullptr, 0);
    return XXH3_64bits(r.data + offset, std::min(size, r.size - offset));
}
size_t slices(const GcnSessionRegion& r) { return r.size ? (r.size + kSlice - 1) / kSlice : 1; }

// ── Session state ────────────────────────────────────────────────────────
enum class Mode { Off, Record, Play };
// Why playback failed (exit status 2). Refused: this run cannot replay the
// recording (identity, version, disc). Diverged: strict playback found a
// state or event difference. Corrupt: the recording itself is damaged.
enum class Failure { None, Refused, Diverged, Corrupt };
struct Part { const char* name; std::string expected, actual; };

struct Session {
    Mode mode = Mode::Off;
    // Recording lifecycle, also read by the translation thread (renderer
    // path rows): stopped, an X row ended the recording early; closed,
    // gcn_session_close began; ended, E or X was written and the writer ended,
    // so nothing may follow. Rows are emitted only under emit_mutex.
    std::atomic<bool> stopped{false}, closed{false}, ended{false};
    std::atomic<uint64_t> record_field{0};  // the machine's field, for X rows from any thread
    bool failed = false, finished = false;
    Failure failure = Failure::None;
    // Playback ended before the recording did (host stop, development
    // intervention): nothing diverged, but not everything was verified.
    bool incomplete = false;
    std::string recording_stop;  // the recording's own X reason, when it has one
    bool full = false;
    GcnSessionOptions options{};
    std::string dir, path, report_dir;
    std::unique_ptr<ReplayWriter> writer;
    uint64_t bytes = 0, cap = kDefaultCap;
    // Admission state (both directions)
    bool have_input = false; GcnSessionInput input{}; uint64_t admit_seq = 0;
    bool have_mouse[GCN_SESSION_PORTS] = {}; bool mouse_present[GCN_SESSION_PORTS] = {};
    GcnSessionMouse mouse[GCN_SESSION_PORTS] = {}; uint64_t mouse_seq = 0;
    bool have_view = false; GcnSessionView view{};
    uint64_t field = 0, cycles = 0;
    // Playback
    std::FILE* stream = nullptr;
    std::string peeked; bool has_peek = false, eof = false, truncated = false, overlong = false;
    std::map<std::string, std::string> header;
    std::vector<std::vector<uint8_t>> media;
    uint64_t verified = 0, last_verified_field = 0;
    // Inputs-only playback: the first divergence and per-part counts.
    bool diverged = false, render_reported = false;
    uint64_t first_divergence = 0, divergent_fields = 0, event_resyncs = 0;
    std::map<std::string, uint64_t> mismatches;
    std::string end_reason;
    std::FILE* full_log = nullptr;
    GcnSessionRegion mem1{}, aram{};
    // Disc identity worker
    std::thread disc_thread; std::atomic<bool> disc_cancel{false};
    GcnSessionStats stats{};
    std::string line; // reused row buffer
};
Session S;

// ── Renderer path ────────────────────────────────────────────────────────
// A set of pipeline hashes on the draw path: open addressing, no allocation
// per lookup. Key 0 is held by a flag.
struct PipelineSet {
    std::vector<uint64_t> slots;
    size_t used = 0;
    bool zero = false;
    static size_t mix(uint64_t v) {
        v ^= v >> 33; v *= 0xff51afd7ed558ccdull; v ^= v >> 33;
        return size_t(v);
    }
    bool contains(uint64_t key) const {
        if (!key) return zero;
        if (slots.empty()) return false;
        const size_t mask = slots.size() - 1;
        for (size_t i = mix(key) & mask;; i = (i + 1) & mask) {
            if (slots[i] == key) return true;
            if (!slots[i]) return false;
        }
    }
    bool insert(uint64_t key) {  // true when new
        if (!key) { const bool added = !zero; zero = true; return added; }
        if ((used + 1) * 2 > slots.size()) {
            std::vector<uint64_t> old;
            old.swap(slots);
            slots.assign(old.empty() ? 1024 : old.size() * 2, 0);
            used = 0;
            for (const uint64_t k : old) if (k) insert(k);
        }
        const size_t mask = slots.size() - 1;
        for (size_t i = mix(key) & mask;; i = (i + 1) & mask) {
            if (slots[i] == key) return false;
            if (!slots[i]) { slots[i] = key; ++used; return true; }
        }
    }
    size_t size() const { return used + (zero ? 1u : 0u); }
};

// The usable start set, captured after the renderer prepared its cache and
// before recording begins (it lives across reset_session).
struct RenderStart {
    bool captured = false;
    std::string none;               // non-empty: no start set, and why
    std::vector<uint64_t> pipelines; // sorted, unique
};
RenderStart RS;

std::string hex64(uint64_t v);
struct Transition { uint64_t draw, pipeline, field; };
// A draw whose actual path differed from the requested one (D row).
struct Outcome {
    uint64_t draw = 0, pipeline = 0, field = 0;
    uint32_t refusal = 0;
    unsigned requested = 0, drawn = 0, host = 0;
};
// Session renderer-path state. Touched only by the translation thread once
// the session runs (begin/close are ordered around it by the caller, which
// installs the hook after begin and clears it before close).
struct RenderPath {
    bool gated = false;      // the recording carries a start set
    PipelineSet usable;      // start set plus pipelines switched so far
    uint64_t draws = 0;      // decide calls: the draw ordinal
    bool have_last = false; uint64_t last = 0;  // the previous draw's usable pipeline
    std::vector<Transition> transitions;        // playback: every recorded R
    size_t next = 0;
    std::vector<Outcome> outcomes;              // playback: every recorded D
    size_t next_outcome = 0;
};
const char* path_name(unsigned path) {
    return path == GCN_SESSION_PATH_SPECIALIZED ? "specialized" : path == GCN_SESSION_PATH_GENERAL ? "general"
         : path == GCN_SESSION_PATH_SKIPPED ? "skipped" : "unknown";
}
std::string describe_outcome(uint64_t draw, uint64_t pipeline, unsigned requested, unsigned drawn, uint32_t refusal,
                             unsigned host, uint64_t field) {
    return "draw " + std::to_string(draw) + " pipeline " + hex64(pipeline) + " requested " + path_name(requested) +
           " drew " + path_name(drawn) + " refusal " + std::to_string(refusal) + (host ? " (host capability)" : "") +
           " (field " + std::to_string(field) + ")";
}
RenderPath RP;
// A render-path divergence found on the translation thread, reported by the
// next field edge on the machine thread.
std::mutex render_mismatch_mutex;
std::atomic<bool> render_mismatch{false};
std::atomic<uint64_t> render_mismatches{0};  // every mismatching switch (inputs-only counts them)
std::string render_want, render_have, render_detail;

void render_diverged(const std::string& want, const std::string& have, const std::string& detail) {
    render_mismatches.fetch_add(1, std::memory_order_relaxed);
    std::lock_guard lock(render_mismatch_mutex);
    if (render_mismatch.load(std::memory_order_relaxed)) return;
    render_want = want; render_have = have; render_detail = detail;
    render_mismatch.store(true, std::memory_order_release);
}

// Rows can come from the machine thread and a worker translation thread.
std::recursive_mutex emit_mutex;

// ── Recording ────────────────────────────────────────────────────────────
// X <field> <cause> <reason>. cause: cap (the per-session byte cap), writer
// (the bounded queue was full or the writer failed) or intervention (a
// development action). Playback reports cap and writer stops as truncation.
void stop_recording(const char* cause, const std::string& why) {
    std::lock_guard lock(emit_mutex);
    if (S.mode != Mode::Record || S.stopped || S.ended) return;
    S.stopped = true;
    const uint64_t field = S.record_field.load();
    std::fprintf(stderr, "[session-record] stopped at field %" PRIu64 ": %s; the recording through the "
                 "previous field remains replayable\n", field, why.c_str());
    char row[kLine];
    std::snprintf(row, sizeof row, "X %" PRIu64 " %s %.900s\n", field, cause, why.c_str());
    // Best effort: a full queue may refuse the stop row as well.
    if (S.writer) { (void)S.writer->line(row); (void)S.writer->end(); }
    S.ended = true;  // nothing follows X
}
bool emit(const char* row, size_t n) {
    std::lock_guard lock(emit_mutex);
    // After E or X the writer has ended: a late row (a translation thread
    // still drawing during shutdown) is dropped without a message.
    if (S.mode != Mode::Record || S.stopped || S.ended || !S.writer) return false;
    if (S.bytes + n > S.cap) {
        std::string why = "per-session cap of " + std::to_string(S.cap) + " bytes reached";
        // Name a renderer path row: its draw is the first one the recording
        // cannot express, and the recording ends before it.
        if (n >= 2 && row[0] == 'R' && row[1] == ' ')
            why += " at a renderer path record (" + std::string(row, n && row[n - 1] == '\n' ? n - 1 : n) + ")";
        stop_recording("cap", why);
        return false;
    }
    const uint64_t begin = now_ns();
    S.line.assign(row, n);
    const bool ok = S.writer->line(S.line);
    S.stats.writer_ns += now_ns() - begin;
    if (!ok) {
        const char* why = S.writer->error();
        stop_recording("writer", why ? why : "replay writer refused a record (queue full)");
        return false;
    }
    S.bytes += n; ++S.stats.rows; S.stats.bytes = S.bytes;
    return true;
}
template <class... A> bool emitf(const char* format, A... args) {
    char row[kLine];
    const int n = std::snprintf(row, sizeof row, format, args...);
    return n > 0 && size_t(n) < sizeof row && emit(row, size_t(n));
}

// ── Playback ─────────────────────────────────────────────────────────────
// One record line. Every reader of a recording uses this, so they agree on
// what a record is. The writer never produces a row longer than kLine, so a
// longer line ended by '\n' is a damaged recording (Overlong). Only the final
// line at the real end of the file may lack its '\n', whatever its length:
// that is a recording process that stopped mid-row (Truncated).
enum class LineRead { Line, End, Truncated, Overlong };
LineRead read_line_from(std::FILE* f, std::string& out) {
    out.clear();
    bool overlong = false;
    int c;
    while ((c = std::fgetc(f)) != EOF) {
        if (c == '\n') {
            if (overlong) return LineRead::Overlong;
            if (!out.empty() && out.back() == '\r') out.pop_back();
            return LineRead::Line;
        }
        if (overlong) continue;
        if (out.size() >= kLine) { overlong = true; continue; }
        out.push_back(char(c));
    }
    return out.empty() && !overlong ? LineRead::End : LineRead::Truncated;
}
// Playback's stream. False at the end, a truncated tail (S.truncated) or a
// damaged line (S.overlong; the caller rejects the recording).
bool read_line(std::string& out) {
    switch (read_line_from(S.stream, out)) {
    case LineRead::Line: return true;
    case LineRead::End: return false;
    case LineRead::Truncated: S.truncated = true; return false;
    case LineRead::Overlong: S.overlong = true; return false;
    }
    return false;
}
void reject(uint64_t field, const std::string& row, const std::string& detail);
// The next record that playback compares; host timeline rows are skipped and
// renderer-path rows were read ahead by the render-path scan.
const std::string* peek() {
    if (S.has_peek) return &S.peeked;
    if (S.eof) return nullptr;
    for (;;) {
        if (!read_line(S.peeked)) {
            S.eof = true;
            if (S.overlong)
                reject(S.field, "<a record longer than " + std::to_string(kLine) + " bytes>",
                       "a record line is longer than any record before the end of the recording");
            return nullptr;
        }
        if (S.peeked.size() >= 2 && (S.peeked[0] == 'T' || S.peeked[0] == 'R' || S.peeked[0] == 'D') &&
            S.peeked[1] == ' ')
            continue;
        S.has_peek = true;
        return &S.peeked;
    }
}
void consume() { S.has_peek = false; }

std::string hex64(uint64_t v) { char b[17]; std::snprintf(b, sizeof b, "%016" PRIx64, v); return b; }
std::string json_escape(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '"' || c == '\\') { out += '\\'; out += c; }
        else if (uint8_t(c) < 0x20) { char b[8]; std::snprintf(b, sizeof b, "\\u%04x", c); out += b; }
        else out += c;
    }
    return out;
}
// Empty when playback has no report directory (it could not create one);
// reports are then skipped, never written to the working directory.
std::string report_path(const char* name) {
    return S.report_dir.empty() ? std::string() : utf8(from_utf8(S.report_dir) / name);
}
// Playback without --report-directory: a new replay-<id> directory in the
// recording player's sessions directory (<profile>/sessions/play-<id>/replay
// -> <profile>/sessions/replay-<id>), where retention bounds it. Never the
// working directory.
bool default_report_directory() {
    std::error_code error;
    fs::path recording = fs::absolute(from_utf8(S.dir), error).lexically_normal();
    if (error) return false;
    if (recording.filename().empty()) recording = recording.parent_path();
    const fs::path sessions = recording.parent_path().parent_path();
    if (sessions.empty() || sessions == recording.root_path()) return false;
    const uint64_t stamp = uint64_t(std::chrono::system_clock::now().time_since_epoch().count());
    for (unsigned attempt = 0; attempt < 1000; ++attempt) {
        std::string name = "replay-" + hex64(stamp);
        if (attempt) name += "-" + std::to_string(attempt);
        const fs::path candidate = sessions / name;
        if (fs::create_directories(candidate, error)) {
            S.report_dir = utf8(candidate);
            return true;
        }
        if (error) return false;
    }
    return false;
}
void write_blocks(std::FILE* f, const char* name, const GcnSessionRegion& r) {
    std::fprintf(f, "  \"%s\": [", name);
    for (size_t at = 0, i = 0; r.data && at < r.size; at += kBlock, ++i)
        std::fprintf(f, "%s\"%016" PRIx64 "\"", i ? ", " : "", region_hash(r, at, kBlock));
    std::fprintf(f, "]");
}
void report_divergence(uint64_t field, const std::vector<Part>& parts, const std::string& detail) {
    std::fprintf(stderr, "[session-replay] FIRST DIVERGENCE field=%" PRIu64 " part=%s\n", field,
                 parts.empty() ? "record" : parts[0].name);
    if (!detail.empty()) std::fprintf(stderr, "[session-replay] %s\n", detail.c_str());
    if (S.options.inputs_only)
        std::fprintf(stderr, "[session-replay] inputs-only: recorded inputs keep playing; later divergences are "
                     "counted per part in replay-result.json, not reported\n");
    const std::string path = report_path("replay-divergence.json");
    if (path.empty()) return;
    if (std::FILE* f = open_file(path, "wb")) {
        std::fprintf(f, "{\n  \"recording\": \"%s\",\n  \"field\": %" PRIu64 ",\n  \"fields_verified\": %" PRIu64
                     ",\n  \"inputs_only\": %s,\n  \"detail\": \"%s\",\n  \"parts\": [", json_escape(S.dir).c_str(),
                     field, S.verified, S.options.inputs_only ? "true" : "false", json_escape(detail).c_str());
        for (size_t i = 0; i < parts.size(); ++i)
            std::fprintf(f, "%s\n    {\"name\": \"%s\", \"recorded\": \"%s\", \"replayed\": \"%s\"}", i ? "," : "",
                         parts[i].name, json_escape(parts[i].expected).c_str(), json_escape(parts[i].actual).c_str());
        std::fprintf(f, "\n  ],\n  \"slice_bytes\": %zu,\n  \"block_bytes\": %zu,\n", kSlice, kBlock);
        write_blocks(f, "mem1_blocks", S.mem1);
        std::fprintf(f, ",\n");
        write_blocks(f, "aram_blocks", S.aram);
        std::fprintf(f, "\n}\n");
        std::fclose(f);
        std::fprintf(stderr, "[session-replay] wrote %s\n", path.c_str());
    } else {
        std::fprintf(stderr, "[session-replay] cannot write %s\n", path.c_str());
    }
}
// The first failure decides the outcome; its reason is the result's detail.
void set_failure(Failure kind, const std::string& why) {
    if (S.failed) return;
    S.failed = true;
    S.failure = kind;
    S.end_reason = why;
}
// A state or event divergence. Normal playback stops (exit 2); inputs-only
// playback counts every mismatching part, reports only the first divergence
// and continues.
void diverge(uint64_t field, const std::vector<Part>& parts, const std::string& detail) {
    if (S.failed) return;
    if (S.options.inputs_only) {
        for (const Part& part : parts) ++S.mismatches[part.name];
        if (S.diverged) return;
        S.diverged = true;
        S.first_divergence = field;
    } else {
        set_failure(Failure::Diverged, detail);
    }
    report_divergence(field, parts, detail);
}
// A damaged or unparseable record stops playback in every mode. It is a
// corrupt recording, not a divergence: nothing about this run is reported.
void reject(uint64_t field, const std::string& row, const std::string& detail) {
    if (S.failed) return;
    std::fprintf(stderr, "[session-replay] corrupt recording at field %" PRIu64 ": %s: %.200s\n", field,
                 detail.c_str(), row.c_str());
    set_failure(Failure::Corrupt, detail + ": " + row.substr(0, 200));
}
// complete: the recording's end, its own early stop, or the requested
// --replay-until-field. Otherwise the replay stopped first (incomplete).
void finish(const std::string& why, bool complete = true) {
    if (S.finished || S.failed) return;
    S.finished = true;
    S.incomplete = !complete;
    S.end_reason = why;
}
const char* outcome() {
    switch (S.failure) {
    case Failure::Refused: return "refused";
    case Failure::Corrupt: return "corrupt";
    case Failure::Diverged: return "diverged";
    case Failure::None: break;
    }
    if (S.diverged) return "replayed-with-divergence";
    return S.incomplete ? "incomplete" : "complete";
}
// Parses "<tag> <fields>". Returns the fields after the tag.
const char* fields_of(const std::string& row, char tag) {
    return row.size() >= 2 && row[0] == tag && row[1] == ' ' ? row.c_str() + 2 : nullptr;
}
void end_of_stream() {
    if (S.failed) return;  // a damaged line, already rejected
    if (S.truncated)
        finish("recording ends with a truncated record (the recording process stopped abnormally); "
               "replayed through its last complete record");
    else {
        // No E or X: the process was terminated, or a full queue refused the
        // X row too. Either way the recording was cut short.
        S.truncated = true;
        finish("recording ends without an end record (the recording process was terminated or its writer "
               "fell behind); replayed through its last complete record");
    }
}
// A record that should have been consumed before this point.
bool unexpected(uint64_t field, const std::string& row, const char* what) {
    diverge(field, {{"events", row, what}},
            std::string("the recording has an event the replay did not reach: ") + row);
    return false;
}

// Parsed playback rows, shared by verification and inputs-only catch-up.
struct InputRow { unsigned long long seq = 0, field = 0, cycles = 0; char tick = 0; GcnSessionInput input{}; };
bool parse_input(const char* f, InputRow& row) {
    unsigned connected; char p[4][32];
    if (std::sscanf(f, "%llu %c %llu %llu %x %31s %31s %31s %31s", &row.seq, &row.tick, &row.field, &row.cycles,
                    &connected, p[0], p[1], p[2], p[3]) != 9)
        return false;
    row.input = GcnSessionInput{};
    row.input.connected = connected & 15u;
    for (unsigned i = 0; i < 4; ++i)
        if (!pad_parse(p[i], row.input.port[i])) return false;
    return true;
}
struct MouseRow { unsigned long long seq = 0, field = 0; unsigned port = 0, present = 0; GcnSessionMouse mouse{}; };
bool parse_mouse(const char* f, MouseRow& row) {
    unsigned yaw, pitch, strafe, lock; int visor;
    if (std::sscanf(f, "%llu %llu %u %u %x %x %x %d %u", &row.seq, &row.field, &row.port, &row.present, &yaw, &pitch,
                    &strafe, &visor, &lock) != 9 || row.port >= GCN_SESSION_PORTS)
        return false;
    row.mouse = {bits_float(yaw), bits_float(pitch), bits_float(strafe), visor, lock};
    return true;
}
struct ViewRow { unsigned long long field = 0; GcnSessionView view{}; };
bool parse_view(const char* f, ViewRow& row) {
    unsigned mode, width, height;
    if (std::sscanf(f, "%llu %u %u %u", &row.field, &mode, &width, &height) != 4 || mode > 2) return false;
    row.view = {mode, width, height};
    return true;
}
void apply_input(const InputRow& row) { S.input = row.input; S.have_input = true; }
void apply_mouse(const MouseRow& row) {
    S.have_mouse[row.port] = true;
    S.mouse_present[row.port] = row.present != 0;
    S.mouse[row.port] = row.mouse;
}
void apply_view(const ViewRow& row) { S.have_view = true; S.view = row.view; }

// Inputs-only: a recorded row this build passed without reaching (it
// admitted, read or sampled at different points). The recorded value applies
// late rather than being lost; the event is counted as a divergence.
void inputs_only_late(uint64_t field, const std::string& row, const char* what) {
    ++S.event_resyncs;
    diverge(field, {{"events", row, what}}, std::string("the recording has an event the replay did not reach: ") + row);
}

// Inputs-only, at a field edge: input, view and mouse rows still pending
// before this field's digest row apply in recorded order, and the sequence
// counters move to the recording's, so recorded values keep driving the guest.
bool inputs_only_catch_up(uint64_t field) {
    for (const std::string* r = peek(); r; r = peek()) {
        const std::string row = *r;
        if (const char* f = fields_of(row, 'I')) {
            InputRow in;
            if (!parse_input(f, in)) { reject(field, row, "invalid input record"); return false; }
            apply_input(in);
            S.admit_seq = std::max<uint64_t>(S.admit_seq, in.seq);
        } else if (const char* f = fields_of(row, 'K')) {
            MouseRow k;
            if (!parse_mouse(f, k)) { reject(field, row, "invalid keyboard/mouse record"); return false; }
            apply_mouse(k);
            S.mouse_seq = std::max<uint64_t>(S.mouse_seq, k.seq);
        } else if (const char* f = fields_of(row, 'V')) {
            ViewRow v;
            if (!parse_view(f, v)) { reject(field, row, "invalid view record"); return false; }
            apply_view(v);
        } else {
            return true;
        }
        consume();
        inputs_only_late(field, row, "a field edge");
    }
    return true;
}
} // namespace

// ── Public API ───────────────────────────────────────────────────────────
extern "C" uint64_t gcn_session_hash(const void* data, size_t size, uint64_t seed) {
    return XXH3_64bits_withSeed(data, size, seed);
}

// ── Architectural state digest ───────────────────────────────────────────
namespace {
void digest_fold(GcnSessionDigestBuilder* b) {
    b->seed = XXH3_64bits_withSeed(b->buffer, b->used, b->seed);
    b->used = 0;
}
// Appends one value of `width` bytes, least significant byte first.
// Blocks are always exactly 1024 bytes of the serialized stream, so the
// digest is a function of the byte stream alone, however it was appended.
inline void digest_le(GcnSessionDigestBuilder* b, uint64_t value, unsigned width) {
    for (unsigned i = 0; i < width; ++i) {
        if (b->used == sizeof b->buffer) digest_fold(b);
        b->buffer[b->used++] = uint8_t(value >> (8 * i));
    }
    b->length += width;
}
// Little-endian hosts already hold arrays in the serialized byte order and
// append them as byte runs; every other host serializes value by value.
// GCN_SESSION_DIGEST_PORTABLE forces the portable path (tests check both).
#if !defined(GCN_SESSION_DIGEST_PORTABLE) && \
    ((defined(__BYTE_ORDER__) && __BYTE_ORDER__ == __ORDER_LITTLE_ENDIAN__) || defined(_WIN32))
constexpr bool kLittleEndianHost = true;
#else
constexpr bool kLittleEndianHost = false;
#endif
} // namespace
extern "C" void gcn_session_digest_begin(GcnSessionDigestBuilder* b, uint64_t seed) {
    b->seed = seed; b->length = 0; b->used = 0;
}
extern "C" void gcn_session_digest_u8s(GcnSessionDigestBuilder* b, const uint8_t* v, size_t n) {
    // Bytes have no byte order: copy whole runs (same stream as one at a time).
    while (n) {
        if (b->used == sizeof b->buffer) digest_fold(b);
        const size_t take = std::min(n, sizeof b->buffer - b->used);
        std::memcpy(b->buffer + b->used, v, take);
        b->used += uint32_t(take); b->length += take; v += take; n -= take;
    }
}
extern "C" void gcn_session_digest_bools(GcnSessionDigestBuilder* b, const bool* v, size_t n) {
    for (size_t i = 0; i < n; ++i) digest_le(b, v[i] ? 1u : 0u, 1);
}
extern "C" void gcn_session_digest_u16s(GcnSessionDigestBuilder* b, const uint16_t* v, size_t n) {
    if (kLittleEndianHost) return gcn_session_digest_u8s(b, reinterpret_cast<const uint8_t*>(v), n * 2);
    for (size_t i = 0; i < n; ++i) digest_le(b, v[i], 2);
}
extern "C" void gcn_session_digest_u32s(GcnSessionDigestBuilder* b, const uint32_t* v, size_t n) {
    if (kLittleEndianHost) return gcn_session_digest_u8s(b, reinterpret_cast<const uint8_t*>(v), n * 4);
    for (size_t i = 0; i < n; ++i) digest_le(b, v[i], 4);
}
extern "C" void gcn_session_digest_u64s(GcnSessionDigestBuilder* b, const uint64_t* v, size_t n) {
    if (kLittleEndianHost) return gcn_session_digest_u8s(b, reinterpret_cast<const uint8_t*>(v), n * 8);
    for (size_t i = 0; i < n; ++i) digest_le(b, v[i], 8);
}
extern "C" void gcn_session_digest_f64s(GcnSessionDigestBuilder* b, const double* v, size_t n) {
    static_assert(sizeof(double) == 8, "f64 is IEEE-754 binary64");
    if (kLittleEndianHost) return gcn_session_digest_u8s(b, reinterpret_cast<const uint8_t*>(v), n * 8);
    for (size_t i = 0; i < n; ++i) {
        uint64_t bits;
        std::memcpy(&bits, &v[i], 8);
        digest_le(b, bits, 8);
    }
}
extern "C" uint64_t gcn_session_digest_end(GcnSessionDigestBuilder* b) {
    const uint64_t length = b->length;
    digest_fold(b);
    uint8_t tail[8];
    for (unsigned i = 0; i < 8; ++i) tail[i] = uint8_t(length >> (8 * i));
    return XXH3_64bits_withSeed(tail, sizeof tail, b->seed);
}
extern "C" int gcn_session_mode(void) {
    return S.mode == Mode::Record ? GCN_SESSION_RECORDING : S.mode == Mode::Play ? GCN_SESSION_PLAYING : GCN_SESSION_OFF;
}
extern "C" bool gcn_session_active(void) {
    return S.mode == Mode::Record ? !S.stopped : S.mode == Mode::Play && !S.failed && !S.finished;
}
extern "C" bool gcn_session_failed(void) { return S.mode == Mode::Play && S.failed; }
extern "C" bool gcn_session_finished(void) { return S.mode == Mode::Play && S.finished; }
extern "C" bool gcn_session_diverged(void) { return S.mode == Mode::Play && S.diverged; }
extern "C" const char* gcn_session_directory(void) { return S.dir.c_str(); }
extern "C" uint64_t gcn_session_writer_cpu_ns(void) {
#ifdef _WIN32
    FILETIME start,exit,kernel,user;
    if(writer_clock.worker && GetThreadTimes(writer_clock.worker,&start,&exit,&kernel,&user)) {
        auto ticks=[](FILETIME t){return uint64_t(t.dwHighDateTime)<<32 | t.dwLowDateTime;};
        return (ticks(kernel)+ticks(user))*100;
    }
#endif
    return 0;
}

extern "C" GcnSessionStats gcn_session_stats(void) { return S.stats; }
extern "C" const char* gcn_session_header(const char* key) {
    const auto found = S.header.find(key ? key : "");
    return found == S.header.end() ? nullptr : found->second.c_str();
}

static void reset_session() {
    if (S.disc_thread.joinable()) { S.disc_cancel = true; S.disc_thread.join(); }
    if (S.stream) std::fclose(S.stream);
    if (S.full_log) std::fclose(S.full_log);
    {
        std::lock_guard lock(emit_mutex);
        if (S.writer) (void)S.writer->shutdown();
        S.writer.reset();
    }
    S.stream = nullptr; S.full_log = nullptr;
    S.mode = Mode::Off; S.stopped = false; S.closed = false; S.ended = false; S.record_field = 0;
    S.failed = S.finished = S.full = false;
    S.failure = Failure::None; S.incomplete = false; S.recording_stop.clear();
    S.options = {}; S.dir.clear(); S.path.clear(); S.report_dir.clear();
    S.bytes = 0; S.cap = kDefaultCap;
    S.have_input = false; S.input = {}; S.admit_seq = 0;
    for (unsigned i = 0; i < GCN_SESSION_PORTS; ++i) { S.have_mouse[i] = S.mouse_present[i] = false; S.mouse[i] = {}; }
    S.mouse_seq = 0; S.have_view = false; S.view = {}; S.field = S.cycles = 0;
    S.peeked.clear(); S.has_peek = S.eof = S.truncated = S.overlong = false;
    S.header.clear(); S.media.clear(); S.verified = S.last_verified_field = 0; S.end_reason.clear();
    S.diverged = S.render_reported = false;
    S.first_divergence = S.divergent_fields = S.event_resyncs = 0; S.mismatches.clear();
    S.mem1 = {}; S.aram = {}; S.disc_cancel = false; S.stats = {};
    RP = RenderPath{};
    std::lock_guard lock(render_mismatch_mutex);
    render_mismatch = false; render_want.clear(); render_have.clear(); render_detail.clear();
    render_mismatches = 0;
}

extern "C" bool gcn_session_record_begin(const char* dir, const GcnSessionHeaderLine* lines, size_t count,
                                         const GcnSessionMedia* media, const GcnSessionOptions* options) {
    reset_session();
    if (!dir || !*dir) return false;
    S.options = options ? *options : GcnSessionOptions{};
    S.cap = S.options.byte_cap ? S.options.byte_cap : kDefaultCap;
    S.full = S.options.verify_full;
    S.dir = dir;
    std::error_code error;
    fs::create_directories(from_utf8(S.dir), error);
    S.path = utf8(from_utf8(S.dir) / "session.replay");
    if (fs::exists(from_utf8(S.path), error)) {
        std::fprintf(stderr, "[session-record] %s already holds a recording; Gameplay Diagnostics recording "
                     "is off for this session\n", S.dir.c_str());
        return false;
    }
    std::string header = "GCNREPLAY " + std::to_string(GCN_SESSION_FORMAT) + "\n";
    for (size_t i = 0; i < count; ++i)
        if (lines[i].key && lines[i].value) header += std::string(lines[i].key) + " " + lines[i].value + "\n";
    std::vector<std::pair<std::vector<uint8_t>, char>> blobs;
    auto pack = [&blobs](const uint8_t* data, size_t size, char kind) {
        uLongf packed = compressBound(uLong(size));
        std::vector<uint8_t> blob(static_cast<size_t>(packed));
        if (compress2(blob.data(), &packed, data, uLong(size), Z_BEST_SPEED) != Z_OK) return false;
        blob.resize(packed);
        blobs.emplace_back(std::move(blob), kind);
        return true;
    };
    if (media) {
        char text[160];
        header += "SRAM ";
        for (unsigned i = 0; i < sizeof(media->sram); ++i) { std::snprintf(text, 3, "%02x", media->sram[i]); header += text; }
        std::snprintf(text, sizeof text, "\nRTC %08x %u\n", media->rtc_counter, media->rtc_running ? 1u : 0u);
        header += text;
        for (unsigned slot = 0; slot < 2; ++slot) {
            const auto& card = media->card[slot];
            if (!card.data || !card.size) {
                std::snprintf(text, sizeof text, "CARD%c none\n", 'A' + slot);
                header += text;
                continue;
            }
            if (!pack(card.data, card.size, char('A' + slot))) {
                std::fprintf(stderr, "[session-record] cannot compress the memory card image; recording is off\n");
                return false;
            }
            std::snprintf(text, sizeof text, "CARD%c image %u %016" PRIx64 "\n", 'A' + slot, card.size,
                          XXH3_64bits(card.data, card.size));
            header += text;
        }
    }
    // Renderer pipelines usable at start: a draw uses one of them, or one
    // listed by a later R row, specialized; any other uses the fallback.
    if (!RS.captured) header += "RSTART none not-captured\n";
    else if (!RS.none.empty()) header += "RSTART none " + RS.none + "\n";
    else {
        std::vector<uint8_t> bytes(RS.pipelines.size() * 8);
        for (size_t i = 0; i < RS.pipelines.size(); ++i)
            for (unsigned b = 0; b < 8; ++b) bytes[i * 8 + b] = uint8_t(RS.pipelines[i] >> (8 * b));
        if (!pack(bytes.data(), bytes.size(), 'P')) {
            std::fprintf(stderr, "[session-record] cannot compress the renderer start set; recording is off\n");
            return false;
        }
        char text[96];
        std::snprintf(text, sizeof text, "RSTART %zu %016" PRIx64 "\n", RS.pipelines.size(),
                      XXH3_64bits(bytes.data(), bytes.size()));
        header += text;
        RP.gated = true;
        for (const uint64_t p : RS.pipelines) RP.usable.insert(p);
    }
    RS = RenderStart{};
    header += S.full ? "DIGEST full\n" : "DIGEST slice " + std::to_string(kSlice) + "\n";
#ifdef _WIN32
    const auto before=process_threads();
#endif
    S.writer = ReplayWriter::create_with_capacity(ReplayWriter::Format::Hashed64, S.options.queue_bytes);
#ifdef _WIN32
    writer_clock.bind(before);
#endif
    if (!S.writer || !S.writer->begin(S.path, header, {}, {})) {
        std::fprintf(stderr, "[session-record] cannot start the replay writer for %s; recording is off\n", S.dir.c_str());
        S.writer.reset();
        return false;
    }
    S.mode = Mode::Record;
    S.bytes = header.size();
    for (const auto& blob : blobs) {
        if (!S.writer->snapshot(blob.first.data(), blob.first.size(), blob.second)) {
            stop_recording("writer", "cannot queue the recorded media");
            return false;
        }
        S.bytes += blob.first.size();
    }
    if (S.options.report_directory) S.report_dir = S.options.report_directory;
    std::fprintf(stderr, "[session-record] recording %s (Gameplay Diagnostics; background writer; cap %" PRIu64
                 " MiB; digest %s)\n", S.dir.c_str(), S.cap >> 20, S.full ? "full" : "slice");
    return true;
}

static bool check_line(const GcnSessionHeaderLine& line, std::string* refusal);

extern "C" bool gcn_session_replay_begin(const char* dir, const GcnSessionHeaderLine* expected, size_t count,
                                         const GcnSessionOptions* options, GcnSessionMedia* media) {
    reset_session();
    S.mode = Mode::Play;
    S.options = options ? *options : GcnSessionOptions{};
    S.dir = dir ? dir : "";
    S.path = utf8(from_utf8(S.dir) / "session.replay");
    auto refuse = [](const std::string& why) {
        std::fprintf(stderr, "[session-replay] refused: %s\n", why.c_str());
        set_failure(Failure::Refused, why);
        return false;
    };
    if (S.options.report_directory && *S.options.report_directory) S.report_dir = S.options.report_directory;
    // A damaged recording: a record or media blob that does not parse or
    // does not match its recorded identity.
    auto corrupt = [](const std::string& why) {
        std::fprintf(stderr, "[session-replay] corrupt recording: %s\n", why.c_str());
        set_failure(Failure::Corrupt, why);
        return false;
    };
    S.stream = open_file(S.path, "rb");
    if (!S.stream) return refuse("cannot open " + S.path);
    // Without a report directory, one is created only for a recording that
    // exists.
    if (S.report_dir.empty()) {
        if (!default_report_directory())
            return refuse("no report directory: pass one or keep the recording in <profile>/sessions/<session>/replay");
        std::fprintf(stderr, "[session-replay] reports and the replay renderer cache go to %s\n", S.report_dir.c_str());
    }
    std::string row;
    const bool magic = read_line(row);
    unsigned format = 0;
    if (magic && std::sscanf(row.c_str(), "GCNREPLAY %u", &format) == 1 && format && format < GCN_SESSION_FORMAT)
        return refuse("recording format " + std::to_string(format) + " predates format " +
                      std::to_string(GCN_SESSION_FORMAT) + " (its state digest hashed host struct bytes, which this "
                      "build no longer computes); this build cannot verify it, record the session again");
    if (!magic || row != "GCNREPLAY " + std::to_string(GCN_SESSION_FORMAT))
        return refuse("not a GCNREPLAY " + std::to_string(GCN_SESSION_FORMAT) + " recording (" + row.substr(0, 64) + ")");
    // Header lines are "<WORD> <value>"; the first one-letter tag starts records.
    for (;;) {
        if (!read_line(row))
            return corrupt(S.overlong ? "a header line is longer than " + std::to_string(kLine) + " bytes"
                                      : std::string("the recording header is incomplete"));
        const size_t space = row.find(' ');
        if (space == 1) { S.peeked = row; S.has_peek = true; break; }
        if (space == std::string::npos || space < 2) return corrupt("invalid header line: " + row);
        S.header[row.substr(0, space)] = row.substr(space + 1);
    }
    std::string refusal;  // every difference is printed; the first one is the result's detail
    for (size_t i = 0; i < count; ++i) {
        std::string why;
        if (!check_line(expected[i], &why) && refusal.empty()) refusal = why;
    }
    if (!refusal.empty()) { set_failure(Failure::Refused, refusal); return false; }
    // Recorded console media.
    GcnSessionMedia out{};
    const char* sram = gcn_session_header("SRAM");
    const char* rtc = gcn_session_header("RTC");
    if (!sram || std::strlen(sram) != 128 || !rtc) return corrupt("the recording has no SRAM/RTC image");
    for (unsigned i = 0; i < 64; ++i) {
        unsigned v;
        if (std::sscanf(sram + i * 2, "%2x", &v) != 1) return corrupt("invalid SRAM image");
        out.sram[i] = uint8_t(v);
    }
    unsigned counter, running;
    if (std::sscanf(rtc, "%x %u", &counter, &running) != 2 || running > 1) return corrupt("invalid RTC record");
    out.rtc_counter = counter; out.rtc_running = uint8_t(running);
    const std::string state_path = S.path + ".state";
    std::FILE* states = nullptr;
    S.media.resize(2);
    for (unsigned slot = 0; slot < 2; ++slot) {
        const std::string key = std::string("CARD") + char('A' + slot);
        const char* card = gcn_session_header(key.c_str());
        if (!card) return corrupt("the recording has no " + key + " record");
        if (!std::strcmp(card, "none")) continue;
        unsigned size; uint64_t digest;
        if (std::sscanf(card, "image %u %" SCNx64, &size, &digest) != 2 || !size || size > 64u * 1024u * 1024u)
            return corrupt("invalid " + key + " record");
        const std::string* s = peek();
        unsigned long long offset, packed; uint64_t hash; char kind;
        if (!s || std::sscanf(s->c_str(), "S %llu %llu %" SCNx64 " %c", &offset, &packed, &hash, &kind) != 4 ||
            kind != char('A' + slot) || packed > 256ull * 1024 * 1024)
            return corrupt("the recording's " + key + " image record is missing");
        consume();
        if (!states && !(states = open_file(state_path, "rb"))) return refuse("cannot open " + state_path);
        std::vector<uint8_t> blob(static_cast<size_t>(packed));
        if (seek_file(states, offset) ||
            std::fread(blob.data(), 1, blob.size(), states) != blob.size() ||
            recomp::diagnostics::replay_hash(blob.data(), blob.size()) != hash) {
            std::fclose(states);
            return corrupt("the recorded " + key + " image is missing or damaged");
        }
        auto& raw = S.media[slot];
        raw.resize(size);
        uLongf length = size;
        if (uncompress(raw.data(), &length, blob.data(), uLong(blob.size())) != Z_OK || length != size ||
            XXH3_64bits(raw.data(), raw.size()) != digest) {
            std::fclose(states);
            return corrupt("the recorded " + key + " image does not decompress to its recorded identity");
        }
        out.card[slot].data = raw.data();
        out.card[slot].size = size;
    }
    // Renderer pipelines usable at the recording's start.
    const char* rstart = gcn_session_header("RSTART");
    if (!rstart) {
        if (states) std::fclose(states);
        return corrupt("the recording has no RSTART record");
    }
    if (!std::strncmp(rstart, "none ", 5)) {
        // Software and all-blocking renderers make no timing-dependent choice.
        if (std::strcmp(rstart + 5, "software-renderer") && std::strcmp(rstart + 5, "renderer-blocking") &&
            std::strcmp(rstart + 5, "no-renderer"))
            std::fprintf(stderr, "[session-replay] warning: the recording has no renderer start set (%s); draws "
                         "choose their pipeline by this run's readiness and GPU bytes the game reads can differ\n",
                         rstart + 5);
    } else {
        unsigned long long count = 0; uint64_t digest = 0;
        if (std::sscanf(rstart, "%llu %" SCNx64, &count, &digest) != 2 || count > (1ull << 24)) {
            if (states) std::fclose(states);
            return corrupt("invalid RSTART record");
        }
        const std::string* s = peek();
        unsigned long long offset, packed; uint64_t hash; char kind;
        if (!s || std::sscanf(s->c_str(), "S %llu %llu %" SCNx64 " %c", &offset, &packed, &hash, &kind) != 4 ||
            kind != 'P' || packed > 256ull * 1024 * 1024) {
            if (states) std::fclose(states);
            return corrupt("the recording's renderer start set record is missing");
        }
        consume();
        if (!states && !(states = open_file(state_path, "rb"))) return refuse("cannot open " + state_path);
        std::vector<uint8_t> blob(static_cast<size_t>(packed));
        std::vector<uint8_t> raw(static_cast<size_t>(count * 8) + 1);  // +1: never a null destination
        uLongf length = uLongf(raw.size());
        if (seek_file(states, offset) || std::fread(blob.data(), 1, blob.size(), states) != blob.size() ||
            recomp::diagnostics::replay_hash(blob.data(), blob.size()) != hash ||
            uncompress(raw.data(), &length, blob.data(), uLong(blob.size())) != Z_OK || length != count * 8 ||
            XXH3_64bits(raw.data(), size_t(length)) != digest) {
            std::fclose(states);
            return corrupt("the recorded renderer start set is missing or damaged");
        }
        RP.gated = true;
        for (size_t i = 0; i < count; ++i) {
            uint64_t p = 0;
            for (unsigned b = 0; b < 8; ++b) p |= uint64_t(raw[i * 8 + b]) << (8 * b);
            RP.usable.insert(p);
        }
        std::fprintf(stderr, "[session-replay] renderer path: %llu pipeline(s) usable at start; draws follow the "
                     "recording, not this run's compile progress\n", count);
    }
    if (states) { std::fclose(states); states = nullptr; }
    {
        // Every R and D row, read ahead in one pass (rows come in draw order;
        // the main reader skips them). The same line reader as playback: a
        // truncated tail ends the scan, a damaged line refuses the recording
        // here as it would later.
        std::FILE* scan = open_file(S.path, "rb");
        if (!scan) return refuse("cannot open " + S.path);
        std::string line;
        uint64_t previous = 0, previous_outcome = 0;
        for (;;) {
            const LineRead read = read_line_from(scan, line);
            if (read == LineRead::End || read == LineRead::Truncated) break;
            if (read == LineRead::Overlong) {
                std::fclose(scan);
                return corrupt("a record line is longer than " + std::to_string(kLine) + " bytes");
            }
            if (line.size() < 2 || line[1] != ' ' || (line[0] != 'R' && line[0] != 'D')) continue;
            if (line[0] == 'R') {
                unsigned long long draw, field; uint64_t pipeline;
                if (!RP.gated || std::sscanf(line.c_str() + 2, "%llu %" SCNx64 " %llu", &draw, &pipeline, &field) != 3 ||
                    draw <= previous) {
                    std::fclose(scan);
                    return corrupt("invalid renderer path record: " + line);
                }
                previous = draw;
                RP.transitions.push_back({draw, pipeline, field});
                continue;
            }
            unsigned long long draw, field; uint64_t pipeline; unsigned requested, drawn, refusal, host;
            if (std::sscanf(line.c_str() + 2, "%llu %" SCNx64 " %u %u %u %u %llu", &draw, &pipeline, &requested, &drawn,
                            &refusal, &host, &field) != 7 || draw <= previous_outcome || !draw ||
                (requested != GCN_SESSION_PATH_SPECIALIZED && requested != GCN_SESSION_PATH_GENERAL) ||
                drawn < GCN_SESSION_PATH_SPECIALIZED || drawn > GCN_SESSION_PATH_SKIPPED || drawn == requested ||
                host > 1) {
                std::fclose(scan);
                return corrupt("invalid renderer outcome record: " + line);
            }
            previous_outcome = draw;
            Outcome outcome;
            outcome.draw = draw; outcome.pipeline = pipeline; outcome.field = field; outcome.refusal = refusal;
            outcome.requested = requested; outcome.drawn = drawn; outcome.host = host;
            RP.outcomes.push_back(outcome);
        }
        std::fclose(scan);
        if (!RP.transitions.empty() || !RP.outcomes.empty())
            std::fprintf(stderr, "[session-replay] renderer path: %zu recorded switch(es), %zu draw(s) the general "
                         "path refused\n", RP.transitions.size(), RP.outcomes.size());
    }
    const char* digest = gcn_session_header("DIGEST");
    if (!digest) return corrupt("the recording has no DIGEST layout");
    S.full = !std::strcmp(digest, "full");
    if (!S.full && std::strcmp(digest, ("slice " + std::to_string(kSlice)).c_str()))
        return refuse(std::string("unsupported digest layout: ") + digest);
    if (S.options.verify_full && !S.full) {
        // A slice recording cannot be compared in full. Log full 1 MiB block
        // hashes per field so two replays (or a full recording) pin the field.
        const std::string log = report_path("replay-full.log");
        S.full_log = open_file(log, "wb");
        if (!S.full_log) return refuse("cannot write " + log);
        std::fprintf(stderr, "[session-replay] slice recording: writing per-field full block hashes to %s\n", log.c_str());
    }
    if (media) *media = out;
    std::fprintf(stderr, "[session-replay] playing %s; every field is verified (digest %s)%s%s\n", S.dir.c_str(),
                 S.full ? "full" : "slice", S.options.paced_from_field ? "; unpaced and muted until the paced field" : "",
                 S.options.inputs_only ? "; inputs-only: the first divergence is reported once and playback continues"
                                       : "");
    return true;
}

extern "C" void gcn_session_render_start(const uint64_t* pipelines, size_t count, const char* none_reason) {
    RS = RenderStart{};
    RS.captured = true;
    if (none_reason && *none_reason) { RS.none = none_reason; return; }
    if (pipelines && count) RS.pipelines.assign(pipelines, pipelines + count);
    std::sort(RS.pipelines.begin(), RS.pipelines.end());
    RS.pipelines.erase(std::unique(RS.pipelines.begin(), RS.pipelines.end()), RS.pipelines.end());
    std::fprintf(stderr, "[session-record] renderer path: %zu pipeline(s) usable at start\n", RS.pipelines.size());
}

extern "C" int gcn_session_render_decide(const GcnSessionRenderDraw* d, uint64_t field) {
    if (!d) return 0;
    const int ready = d->ready ? 1 : 0;
    const uint64_t pipeline = d->pipeline;
    if (S.mode == Mode::Record) {
        if (S.stopped || S.closed) return ready;
        const uint64_t draw = ++RP.draws;
        ++S.stats.render_draws;
        // Host-only: the live choice is readiness, unchanged, for every draw.
        if (!RP.gated || !d->choice) return ready;
        if (!ready || (RP.have_last && RP.last == pipeline)) return ready;
        RP.have_last = true; RP.last = pipeline;
        if (RP.usable.insert(pipeline)) {
            ++S.stats.render_transitions;
            emitf("R %" PRIu64 " %016" PRIx64 " %" PRIu64 "\n", draw, pipeline, field);
        }
        return ready;
    }
    if (S.mode != Mode::Play) return ready;
    const uint64_t draw = ++RP.draws;
    ++S.stats.render_draws;
    if (RP.next < RP.transitions.size()) {
        const Transition& t = RP.transitions[RP.next];
        if (t.draw == draw) {
            ++RP.next;
            if (!d->choice || t.pipeline != pipeline) {
                render_diverged("pipeline " + hex64(t.pipeline) + " at draw " + std::to_string(t.draw) +
                                    " (field " + std::to_string(t.field) + ")",
                                (d->choice ? "pipeline " + hex64(pipeline) : std::string("a draw without a choice (") +
                                     (d->specialized ? "refusal " + std::to_string(d->refusal) : "general-only") + ")") +
                                    " at draw " + std::to_string(draw) + " (field " + std::to_string(field) + ")",
                                "the recording first drew a different pipeline specialized at this draw");
                // Inputs-only: a different build's draw stream shifts; keep the
                // recording's specialized set as of this draw ordinal.
                if (S.options.inputs_only && RP.usable.insert(t.pipeline)) ++S.stats.render_transitions;
            } else {
                RP.usable.insert(pipeline);
                ++S.stats.render_transitions;
            }
        }
    }
    if (!RP.gated || !d->choice) return ready;
    bool use;
    if (RP.have_last && RP.last == pipeline) use = true;
    else if ((use = RP.usable.contains(pipeline))) { RP.have_last = true; RP.last = pipeline; }
    if (use && !ready) ++S.stats.render_waits;
    return use ? 1 : 0;
}

extern "C" void gcn_session_render_drawn(const GcnSessionRenderDraw* d, uint64_t field) {
    if (!d) return;
    const uint64_t draw = RP.draws;  // the draw decide just counted
    const bool differs = d->drawn != d->requested;
    const unsigned host = d->host_refusal ? 1u : 0u;
    if (S.mode == Mode::Record) {
        if (S.stopped || S.closed || !differs) return;
        ++S.stats.render_outcomes;
        emitf("D %" PRIu64 " %016" PRIx64 " %u %u %u %u %" PRIu64 "\n", draw, d->pipeline, unsigned(d->requested),
              unsigned(d->drawn), unsigned(d->refusal), host, field);
        return;
    }
    if (S.mode != Mode::Play) return;
    // A recorded outcome this run passed without repeating it.
    while (RP.next_outcome < RP.outcomes.size() && RP.outcomes[RP.next_outcome].draw < draw) {
        const Outcome& o = RP.outcomes[RP.next_outcome++];
        render_diverged(describe_outcome(o.draw, o.pipeline, o.requested, o.drawn, o.refusal, o.host, o.field),
                        "draw " + std::to_string(o.draw) + " drew its requested path",
                        "the recording drew a draw on another path than requested; this run did not");
    }
    const Outcome* want = RP.next_outcome < RP.outcomes.size() && RP.outcomes[RP.next_outcome].draw == draw
                              ? &RP.outcomes[RP.next_outcome++] : nullptr;
    if (!want && !differs) return;
    if (want) ++S.stats.render_outcomes;
    if (want && differs && want->pipeline == d->pipeline && want->requested == d->requested &&
        want->drawn == d->drawn && want->refusal == d->refusal && want->host == host)
        return;
    const std::string have = differs ? describe_outcome(draw, d->pipeline, d->requested, d->drawn, d->refusal, host, field)
                                     : "draw " + std::to_string(draw) + " drew its requested path (" +
                                           path_name(d->requested) + ")";
    render_diverged(want ? describe_outcome(want->draw, want->pipeline, want->requested, want->drawn, want->refusal,
                                            want->host, want->field)
                         : "draw " + std::to_string(draw) + " drew its requested path",
                    have, "the recording and this run drew this draw on different paths");
}

extern "C" void gcn_session_render_failed(const char* why) {
    const std::string reason = why ? why : "the renderer path hook could not be installed";
    if (S.mode == Mode::Record) stop_recording("renderer", reason);
    else if (S.mode == Mode::Play) {
        std::fprintf(stderr, "[session-replay] refused: %s\n", reason.c_str());
        set_failure(Failure::Refused, reason);
    }
}

extern "C" int gcn_session_render_cache(char* dir, size_t dir_size, const char* seed_in, char* seed, size_t seed_size) {
    if (S.mode != Mode::Play || S.closed) return 0;
    if (S.report_dir.empty()) return -1;
    std::error_code error;
    const fs::path base = from_utf8(S.report_dir);
    fs::path root = base / "render-cache";
    for (unsigned n = 2; fs::exists(root, error) && n < 1000; ++n) root = base / ("render-cache-" + std::to_string(n));
    if (!fs::create_directories(root, error)) {
        std::fprintf(stderr, "[session-replay] cannot create %s\n", utf8(root).c_str());
        return -1;
    }
    std::string copied;
    if (seed_in && *seed_in) {
        const fs::path source = from_utf8(seed_in);
        if (fs::is_regular_file(source, error)) {
            const fs::path target = root / "recipe-seed" / source.filename();
            fs::create_directories(target.parent_path(), error);
            if (!fs::copy_file(source, target, fs::copy_options::overwrite_existing, error)) {
                std::fprintf(stderr, "[session-replay] cannot copy the recipe seed %s\n", seed_in);
                return -1;
            }
            copied = utf8(target);
        }
    }
    const std::string made = utf8(root);
    if (made.size() + 1 > dir_size || copied.size() + 1 > seed_size) return -1;
    std::memcpy(dir, made.c_str(), made.size() + 1);
    std::memcpy(seed, copied.c_str(), copied.size() + 1);
    std::fprintf(stderr, "[session-replay] renderer cache: new empty directory %s%s\n", made.c_str(),
                 copied.empty() ? "" : " with a copied recipe seed (compile speed-up only)");
    return 1;
}

extern "C" bool gcn_session_field(uint64_t field, const GcnSessionDigest* d) {
    if (S.mode == Mode::Off || !d) return true;
    S.field = field; S.cycles = d->cycles;
    S.mem1 = d->mem1; S.aram = d->aram;
    ++S.stats.fields;
    const uint64_t begin = now_ns();
    if (S.mode == Mode::Record) {
        S.record_field = field;
        if (S.stopped) return true;
        char row[kLine];
        int n;
        if (S.full) {
            n = std::snprintf(row, sizeof row, "H %" PRIu64 " %" PRIu64 " %016" PRIx64 " %016" PRIx64 " M:%016" PRIx64
                              " A:%016" PRIx64 "\n", field, d->cycles, d->cpu, d->devices,
                              region_hash(d->mem1, 0, d->mem1.size), region_hash(d->aram, 0, d->aram.size));
        } else {
            const size_t m = size_t(field % slices(d->mem1)), a = size_t(field % slices(d->aram));
            n = std::snprintf(row, sizeof row, "H %" PRIu64 " %" PRIu64 " %016" PRIx64 " %016" PRIx64 " m%zu:%016" PRIx64
                              " a%zu:%016" PRIx64 "\n", field, d->cycles, d->cpu, d->devices,
                              m, region_hash(d->mem1, m * kSlice, kSlice), a, region_hash(d->aram, a * kSlice, kSlice));
        }
        S.stats.digest_ns += now_ns() - begin;
        if (n > 0 && size_t(n) < sizeof row) emit(row, size_t(n));
        return true;
    }
    if (S.failed || S.finished) return false;
    if (!S.render_reported && render_mismatch.load(std::memory_order_acquire)) {
        std::lock_guard lock(render_mismatch_mutex);
        diverge(field, {{"render-path", render_want, render_have}}, render_detail);
        if (!S.options.inputs_only) return false;
        S.render_reported = true;  // further switches are counted, not reported
    }
    if (S.options.inputs_only && !inputs_only_catch_up(field)) return false;
    const std::string* r = peek();
    if (!r) { end_of_stream(); return false; }
    if (const char* f = fields_of(*r, 'E')) { (void)f; consume(); finish("end of recording"); return false; }
    if (const char* f = fields_of(*r, 'X')) {
        unsigned long long stop_field; char cause[16]; int used = 0;
        if (std::sscanf(f, "%llu %15s %n", &stop_field, cause, &used) < 2 || !used ||
            (std::strcmp(cause, "cap") && std::strcmp(cause, "writer") && std::strcmp(cause, "renderer") &&
             std::strcmp(cause, "intervention"))) {
            reject(field, *r, "invalid early-stop record");
            return false;
        }
        const std::string why = f + used;
        consume();
        // The recording itself ended here: everything it holds was verified.
        // A cap or writer stop cut it short (truncated); an intervention ended it.
        S.recording_stop = std::string(cause) + ": " + why;
        if (std::strcmp(cause, "intervention")) S.truncated = true;
        finish("the recording stopped early (" + std::string(cause) + "): " + why);
        return false;
    }
    const char* h = fields_of(*r, 'H');
    if (!h) {
        if (S.options.inputs_only) { reject(field, *r, "unexpected record at a field edge"); return false; }
        return unexpected(field, *r, "a field edge");
    }
    unsigned long long rec_field, rec_cycles; uint64_t cpu, dev;
    char mem[64], ar[64]; int used = 0;
    if (std::sscanf(h, "%llu %llu %" SCNx64 " %" SCNx64 " %63s %63s%n", &rec_field, &rec_cycles, &cpu, &dev,
                    mem, ar, &used) != 6) {
        reject(field, *r, "invalid field record");
        return false;
    }
    std::vector<Part> parts;
    if (rec_field != field)
        parts.push_back({"field", std::to_string(rec_field), std::to_string(field)});
    if (rec_cycles != d->cycles)
        parts.push_back({"cycles", std::to_string(rec_cycles), std::to_string(d->cycles)});
    if (cpu != d->cpu) parts.push_back({"cpu", hex64(cpu), hex64(d->cpu)});
    if (dev != d->devices) parts.push_back({"devices", hex64(dev), hex64(d->devices)});
    auto memory = [&](const char* text, const GcnSessionRegion& region, char slice_tag, char full_tag,
                      const char* name) {
        uint64_t want; unsigned long long index; char tag;
        if (std::sscanf(text, "%c%llu:%" SCNx64, &tag, &index, &want) == 3 && tag == slice_tag) {
            const uint64_t have = region_hash(region, size_t(index) * kSlice, kSlice);
            if (index != field % slices(region) || have != want)
                parts.push_back({name, "slice " + std::to_string(index) + " " + hex64(want),
                                 "slice " + std::to_string(field % slices(region)) + " " + hex64(have)});
        } else if (std::sscanf(text, "%c:%" SCNx64, &tag, &want) == 2 && tag == full_tag) {
            const uint64_t have = region_hash(region, 0, region.size);
            if (have != want) parts.push_back({name, "full " + hex64(want), "full " + hex64(have)});
        } else {
            parts.push_back({name, text, "unparseable"});
        }
    };
    memory(mem, d->mem1, 'm', 'M', "mem1");
    memory(ar, d->aram, 'a', 'A', "aram");
    if (S.full_log) {
        std::fprintf(S.full_log, "%" PRIu64 " %" PRIu64, field, d->cycles);
        for (const GcnSessionRegion* region : {&d->mem1, &d->aram})
            for (size_t at = 0; region->data && at < region->size; at += kBlock)
                std::fprintf(S.full_log, " %016" PRIx64, region_hash(*region, at, kBlock));
        std::fputc('\n', S.full_log);
    }
    S.stats.digest_ns += now_ns() - begin;
    consume();
    if (!parts.empty()) {
        diverge(field, parts, "recorded field " + std::to_string(rec_field) + " differs in " +
                std::to_string(parts.size()) + " part(s)");
        if (!S.options.inputs_only) return false;
        ++S.divergent_fields;
    } else {
        ++S.verified;
        S.last_verified_field = field;
    }
    if (S.options.until_field && field >= S.options.until_field) {
        finish("reached --replay-until-field " + std::to_string(S.options.until_field));
        return false;
    }
    return true;
}

extern "C" bool gcn_session_admit(char tick, uint64_t field, uint64_t cycles, GcnSessionInput* input) {
    if (S.mode == Mode::Off || !input) return true;
    ++S.stats.admissions;
    const uint64_t seq = ++S.admit_seq;
    if (S.mode == Mode::Record) {
        if (S.stopped || (S.have_input && same_input(S.input, *input))) return true;
        char p[4][17];
        for (unsigned i = 0; i < 4; ++i) pad_hex(p[i], input->port[i]);
        if (emitf("I %" PRIu64 " %c %" PRIu64 " %" PRIu64 " %x %s %s %s %s\n", seq, tick, field, cycles,
                  input->connected & 15u, p[0], p[1], p[2], p[3])) {
            S.have_input = true;
            S.input = *input;
        }
        return true;
    }
    if (S.failed || S.finished) {
        if (S.have_input) *input = S.input;
        return false;
    }
    for (const std::string* r = peek(); r; r = peek()) {
        const char* f = fields_of(*r, 'I');
        if (!f) break;
        InputRow in;
        if (!parse_input(f, in)) { reject(field, *r, "invalid input record"); return false; }
        if (in.seq > seq) break;
        if (in.seq < seq) {
            if (!S.options.inputs_only) return unexpected(field, *r, "an earlier input admission");
            const std::string row = *r;  // this build admitted more often: apply late
            apply_input(in);
            consume();
            inputs_only_late(field, row, "an earlier input admission");
            continue;
        }
        if (in.tick != tick || in.field != field || in.cycles != cycles) {
            char have[96];
            std::snprintf(have, sizeof have, "%c field %" PRIu64 " cycles %" PRIu64, tick, field, cycles);
            char want[96];
            std::snprintf(want, sizeof want, "%c field %llu cycles %llu", in.tick, in.field, in.cycles);
            diverge(field, {{"input-position", want, have}},
                    "input admission " + std::to_string(seq) + " happened at a different guest position");
            if (!S.options.inputs_only) return false;
        }
        apply_input(in);
        consume();
        break;
    }
    if (S.have_input) *input = S.input;
    return !S.failed;
}

extern "C" bool gcn_session_mouse(uint64_t field, uint32_t port, bool* present, GcnSessionMouse* mouse) {
    if (S.mode == Mode::Off || !present || !mouse || port >= GCN_SESSION_PORTS) return true;
    const uint64_t seq = ++S.mouse_seq;
    if (S.mode == Mode::Record) {
        if (S.stopped || (S.have_mouse[port] && same_mouse(S.mouse_present[port], S.mouse[port], *present, *mouse)))
            return true;
        const GcnSessionMouse m = *present ? *mouse : GcnSessionMouse{};
        if (emitf("K %" PRIu64 " %" PRIu64 " %u %u %08x %08x %08x %d %u\n", seq, field, port, *present ? 1u : 0u,
                  float_bits(m.yaw), float_bits(m.pitch), float_bits(m.strafe), m.visor_step, m.lock_on)) {
            S.have_mouse[port] = true; S.mouse_present[port] = *present; S.mouse[port] = m;
        }
        return true;
    }
    for (const std::string* r = !S.failed && !S.finished ? peek() : nullptr; r; r = peek()) {
        const char* f = fields_of(*r, 'K');
        if (!f) break;
        MouseRow k;
        if (!parse_mouse(f, k)) { reject(field, *r, "invalid keyboard/mouse record"); return false; }
        if (k.seq > seq) break;
        if (k.seq < seq) {
            if (!S.options.inputs_only) return unexpected(field, *r, "an earlier keyboard/mouse read");
            const std::string row = *r;
            apply_mouse(k);
            consume();
            inputs_only_late(field, row, "an earlier keyboard/mouse read");
            continue;
        }
        if (k.port != port || k.field != field) {
            diverge(field, {{"mouse-position", *r, "port " + std::to_string(port) + " field " +
                             std::to_string(field)}}, "keyboard/mouse read at a different guest position");
            if (!S.options.inputs_only) return false;
        }
        apply_mouse(k);
        consume();
        break;
    }
    *present = S.have_mouse[port] && S.mouse_present[port];
    *mouse = *present ? S.mouse[port] : GcnSessionMouse{};
    return !S.failed;
}

extern "C" bool gcn_session_view(uint64_t field, GcnSessionView* view) {
    if (S.mode == Mode::Off || !view) return true;
    if (S.mode == Mode::Record) {
        if (S.stopped || (S.have_view && S.view.mode == view->mode && S.view.width == view->width &&
                          S.view.height == view->height)) return true;
        if (emitf("V %" PRIu64 " %u %u %u\n", field, view->mode, view->width, view->height)) {
            S.have_view = true; S.view = *view;
        }
        return true;
    }
    for (const std::string* r = !S.failed && !S.finished ? peek() : nullptr; r; r = peek()) {
        const char* f = fields_of(*r, 'V');
        if (!f) break;
        ViewRow v;
        if (!parse_view(f, v)) { reject(field, *r, "invalid view record"); return false; }
        if (v.field > field) break;
        if (v.field < field) {
            if (!S.options.inputs_only) return unexpected(field, *r, "an earlier view change");
            const std::string row = *r;
            apply_view(v);
            consume();
            inputs_only_late(field, row, "an earlier view change");
            continue;
        }
        apply_view(v);
        consume();
        break;
    }
    // Playback forces the recorded framing; the replay window cannot change it.
    *view = S.have_view ? S.view : GcnSessionView{};
    return !S.failed;
}

extern "C" void gcn_session_host_field(uint64_t field, uint64_t wall_ns, uint64_t underruns) {
    if (S.mode != Mode::Record || S.stopped) return;
    emitf("T %" PRIu64 " %" PRIu64 " %" PRIu64 "\n", field, wall_ns / 1000u, underruns);
}

extern "C" bool gcn_session_finish_review(uint64_t field) {
    if (S.mode != Mode::Play || S.closed || S.options.inputs_only || S.failed || S.finished ||
        S.diverged || !field || S.last_verified_field != field || render_mismatch.load(std::memory_order_acquire))
        return false;
    finish("verified review scene at field " + std::to_string(field));
    return true;
}

extern "C" bool gcn_session_fast_forward(uint64_t field) {
    return S.mode == Mode::Play && S.options.paced_from_field && field < S.options.paced_from_field;
}

extern "C" void gcn_session_close(uint64_t field, uint64_t cycles) {
    RS = RenderStart{};  // a start set whose recording never began
    if (S.mode == Mode::Off || S.closed) return;
    S.closed = true;
    if (S.mode == Mode::Record) {
        // The writer is single-producer: E, end and shutdown happen under the
        // emit lock, and every later row is refused (ended). The caller
        // drains the renderer first, so no draw is in flight here.
        const char* why = nullptr;
        {
            std::lock_guard lock(emit_mutex);
            if (!S.stopped && !S.ended) {
                S.field = field;
                S.record_field = field;
                emitf("E %" PRIu64 " %" PRIu64 "\n", field, cycles);
                if (!S.stopped) (void)S.writer->end();
            }
            S.ended = true;
            if (S.disc_thread.joinable()) { S.disc_cancel = true; S.disc_thread.join(); }
            why = S.writer ? S.writer->shutdown() : nullptr;
        }
        if (why) std::fprintf(stderr, "[session-record] the writer reported: %s\n", why);
        std::fprintf(stderr, "[session-record] closed %s: fields=%" PRIu64 " rows=%" PRIu64 " bytes=%" PRIu64
                     " digest_us=%" PRIu64 " writer_us=%" PRIu64 " render_draws=%" PRIu64 " render_switches=%" PRIu64
                     " render_refused_draws=%" PRIu64 "%s\n", S.dir.c_str(), S.stats.fields, S.stats.rows, S.bytes,
                     S.stats.digest_ns / 1000u, S.stats.writer_ns / 1000u, S.stats.render_draws,
                     S.stats.render_transitions, S.stats.render_outcomes, S.stopped ? " (stopped early)" : "");
        return;
    }
    if (!S.failed && !S.render_reported && render_mismatch.load(std::memory_order_acquire)) {
        std::lock_guard lock(render_mismatch_mutex);
        diverge(S.field, {{"render-path", render_want, render_have}}, render_detail);
    }
    if (!S.failed && !S.finished) {
        // The replay process ended (window closed) before the recording did:
        // what was replayed verified, but the rest of the recording was not.
        finish("the replay ended before the recording (stopped by the host)", false);
    }
    // Inputs-only playback that continued past a divergence reports it here.
    const char* result = outcome();
    std::fprintf(stderr, "[session-replay] %s: fields_verified=%" PRIu64 " last_field=%" PRIu64 "%s%s\n", result,
                 S.verified, S.last_verified_field, S.end_reason.empty() ? "" : "; ", S.end_reason.c_str());
    std::string counts;
    if (S.options.inputs_only) {
        for (const auto& [part, count] : S.mismatches)
            counts += (counts.empty() ? "" : ", ") + ("\"" + part + "\": " + std::to_string(count));
        std::fprintf(stderr, "[session-replay] inputs-only: divergent_fields=%" PRIu64 " first_divergence_field=%"
                     PRIu64 " late_events=%" PRIu64 " render_path_mismatches=%" PRIu64 " parts={%s}\n",
                     S.divergent_fields, S.first_divergence, S.event_resyncs, render_mismatches.load(),
                     counts.c_str());
    }
    if (RP.gated || !RP.outcomes.empty() || S.stats.render_outcomes)
        std::fprintf(stderr, "[session-replay] renderer path: draws=%" PRIu64 " switches=%" PRIu64 "/%zu "
                     "waits_for_compile=%" PRIu64 " refused_draws=%" PRIu64 "/%zu\n", S.stats.render_draws,
                     S.stats.render_transitions, RP.transitions.size(), S.stats.render_waits,
                     S.stats.render_outcomes, RP.outcomes.size());
    const std::string path = report_path("replay-result.json");
    if (std::FILE* f = path.empty() ? nullptr : open_file(path, "wb")) {
        std::fprintf(f, "{\n  \"recording\": \"%s\",\n  \"outcome\": \"%s\",\n  \"fields_verified\": %" PRIu64
                     ",\n  \"last_field\": %" PRIu64 ",\n  \"truncated\": %s,\n  \"end\": \"%s\",\n"
                     "  \"digest_us\": %" PRIu64 ",\n  \"render_draws\": %" PRIu64 ",\n  \"render_switches\": %" PRIu64
                     ",\n  \"render_switches_recorded\": %zu,\n  \"render_waits_for_compile\": %" PRIu64
                     ",\n  \"render_refused_draws\": %" PRIu64 ",\n  \"render_refused_draws_recorded\": %zu"
                     ",\n  \"reached_end\": %s,\n  \"recording_stopped_early\": %s,\n  \"recording_stop\": \"%s\""
                     ",\n  \"verdict_exit_code\": %d",
                     json_escape(S.dir).c_str(), result, S.verified, S.last_verified_field,
                     S.truncated ? "true" : "false", json_escape(S.end_reason).c_str(), S.stats.digest_ns / 1000u,
                     S.stats.render_draws, S.stats.render_transitions, RP.transitions.size(), S.stats.render_waits,
                     S.stats.render_outcomes, RP.outcomes.size(), S.finished && !S.incomplete ? "true" : "false", S.recording_stop.empty() ? "false" : "true",
                     json_escape(S.recording_stop).c_str(), gcn_session_exit_code(0));
        if (S.options.inputs_only)
            std::fprintf(f, ",\n  \"inputs_only\": true,\n  \"fields_replayed\": %" PRIu64 ",\n  \"divergent_fields\": %"
                         PRIu64 ",\n  \"first_divergence_field\": %s,\n  \"late_events\": %" PRIu64
                         ",\n  \"render_path_mismatches\": %" PRIu64 ",\n  \"part_mismatches\": {%s}",
                         S.verified + S.divergent_fields, S.divergent_fields,
                         S.diverged ? std::to_string(S.first_divergence).c_str() : "null", S.event_resyncs,
                         render_mismatches.load(), counts.c_str());
        std::fprintf(f, "\n}\n");
        std::fclose(f);
    }
    if (S.full_log) { std::fclose(S.full_log); S.full_log = nullptr; }
    if (S.stream) { std::fclose(S.stream); S.stream = nullptr; }
}

extern "C" int gcn_session_exit_code(int host_code) {
    if (S.mode != Mode::Play) return host_code;
    if (S.failed) return GCN_SESSION_EXIT_FAILED;
    if (host_code) return host_code;  // the runtime itself failed
    if (S.diverged) return GCN_SESSION_EXIT_DIVERGED;
    return S.incomplete ? GCN_SESSION_EXIT_INCOMPLETE : GCN_SESSION_EXIT_COMPLETE;
}

static bool check_line(const GcnSessionHeaderLine& line, std::string* refusal) {
    if (!line.key || line.severity == GCN_SESSION_INFO) return true;
    const char* recorded = gcn_session_header(line.key);
    const std::string mine = line.value ? line.value : "";
    // An identity one side could not compute never matches, not even another
    // unavailable one: strict playback cannot verify it and refuses.
    const bool unavailable = mine == GCN_SESSION_UNAVAILABLE ||
                             (recorded && !std::strcmp(recorded, GCN_SESSION_UNAVAILABLE));
    if (recorded && mine == recorded && !unavailable) return true;
    const std::string what = unavailable ? std::string("identity unavailable; a replay cannot verify it")
                                         : std::string(line.reason ? line.reason : "different value");
    const std::string why = std::string(line.key) + ": " + what +
        " (recorded '" + (recorded ? recorded : "<missing>") + "', this run '" + mine + "')";
    // Inputs-only playback exists to run the recorded inputs on another build
    // or mod plan; every other identity line still applies.
    // RPROFILE (host render profile) also differs between the builds and
    // hosts an inputs-only comparison runs on; it warns there.
    const bool build_line = !std::strcmp(line.key, "BUILD") || !std::strcmp(line.key, "MODS") ||
                            !std::strcmp(line.key, "RPROFILE");
    if (S.options.inputs_only && build_line) {
        std::fprintf(stderr, "[session-replay] warning: inputs-only replay on a different %s: %s\n", line.key,
                     why.c_str());
        return true;
    }
    if (line.severity == GCN_SESSION_WARNING) {
        std::fprintf(stderr, "[session-replay] warning: %s\n", why.c_str());
        return true;
    }
    std::fprintf(stderr, "[session-replay] refused: %s\n", why.c_str());
    if (refusal) *refusal = why;
    return false;
}

extern "C" bool gcn_session_check(const GcnSessionHeaderLine* line) {
    if (S.mode != Mode::Play || !line) return true;
    std::string why;
    if (check_line(*line, &why)) return true;
    set_failure(Failure::Refused, why);
    return false;
}

extern "C" void gcn_session_refuse(const char* why) {
    if (S.mode != Mode::Play) return;
    const std::string reason = why ? why : "unsupported recording";
    std::fprintf(stderr, "[session-replay] refused: %s\n", reason.c_str());
    set_failure(Failure::Refused, reason);
}

extern "C" void gcn_session_suspend(const char* why) {
    const std::string reason = why ? why : "development intervention";
    if (S.mode == Mode::Record) stop_recording("intervention", "development intervention: " + reason);
    else if (S.mode == Mode::Play && !S.failed && !S.finished) {
        // The intervention itself takes effect (guest RAM writes and mods are
        // never rejected); only verification ends, so the replay is incomplete.
        std::fprintf(stderr, "[session-replay] ended by a development intervention (%s); the replay is "
                     "incomplete\n", reason.c_str());
        finish("ended by a development intervention: " + reason, false);
    }
}

static bool file_identity(const std::string& path, uint64_t& out) {
    std::FILE* f = open_file(path, "rb");
    if (!f) return false;
    XXH3_state_t* state = XXH3_createState();
    std::vector<uint8_t> buffer(1u << 20);
    bool ok = state && XXH3_64bits_reset(state) == XXH_OK;
    size_t n;
    while (ok && (n = std::fread(buffer.data(), 1, buffer.size(), f)) != 0)
        ok = XXH3_64bits_update(state, buffer.data(), n) == XXH_OK;
    ok = ok && !std::ferror(f);
    std::fclose(f);
    if (ok) out = XXH3_64bits_digest(state);
    if (state) XXH3_freeState(state);
    return ok;
}

extern "C" bool gcn_session_build_identity(const char* module_path, char* out, size_t size) {
    if (!out || !size) return false;
    std::string exe;
#ifdef _WIN32
    std::wstring wide(32768, L'\0');
    const DWORD length = GetModuleFileNameW(nullptr, wide.data(), DWORD(wide.size()));
    if (!length || length >= wide.size()) return false;
    wide.resize(length);
    exe = utf8(fs::path(wide));
#elif defined(__APPLE__)
    uint32_t length = 0;
    (void)_NSGetExecutablePath(nullptr, &length);  // reports the size needed
    std::string path(size_t(length) + 1, '\0');
    if (!length || _NSGetExecutablePath(path.data(), &length) != 0) return false;
    path.resize(std::strlen(path.c_str()));
    std::error_code error;
    const fs::path resolved = fs::weakly_canonical(fs::path(path), error);  // follow links, as /proc/self/exe does
    exe = error ? path : utf8(resolved);
#else
    // Linux and other /proc hosts. Elsewhere the identity is unavailable and
    // strict playback refuses rather than trusting a placeholder.
    std::error_code error;
    exe = utf8(fs::read_symlink("/proc/self/exe", error));
    if (error || exe.empty()) return false;
#endif
    uint64_t exe_hash = 0, module_hash = 0;
    if (!file_identity(exe, exe_hash)) return false;
    if (module_path && *module_path && !file_identity(module_path, module_hash)) return false;
    if (module_path && *module_path)
        std::snprintf(out, size, "%016" PRIx64 " %016" PRIx64, exe_hash, module_hash);
    else
        std::snprintf(out, size, "%016" PRIx64 " none", exe_hash);
    return true;
}

extern "C" bool gcn_session_disc_identity(const char* disc, char* out, size_t size) {
    if (!out || !size) return false;
    if (!disc || !*disc) return false;
    std::FILE* f = open_file(disc, "rb");
    if (!f) return false;
    uint8_t header[8] = {0};
    long long length = -1;
    if (std::fread(header, 1, sizeof header, f) == sizeof header && !std::fseek(f, 0, SEEK_END)) {
#ifdef _WIN32
        length = _ftelli64(f);
#else
        length = (long long)ftello(f);
#endif
    }
    std::fclose(f);
    if (length < 0) return false;
    char id[7] = {0};
    for (unsigned i = 0; i < 6; ++i) id[i] = header[i] >= 0x20 && header[i] < 0x7f ? char(header[i]) : '?';
    const int n = std::snprintf(out, size, "%s rev%u %lld", id, header[7], length);
    return n > 0 && size_t(n) < size;
}

// ── Disc identity ────────────────────────────────────────────────────────
// Recording hashes the disc on a background thread at the lowest I/O
// priority and writes disc.sha256 beside the recording; a recording that
// ends first has none. Playback hashes synchronously before boot.
extern "C" void gcn_session_hash_disc_async(const char* disc) {
    if (S.mode != Mode::Record || !disc || S.disc_thread.joinable()) return;
    const std::string source = disc, target = utf8(from_utf8(S.dir) / "disc.sha256");
    S.disc_thread = std::thread([source, target] {
#ifdef _WIN32
        SetThreadPriority(GetCurrentThread(), THREAD_MODE_BACKGROUND_BEGIN);
#endif
        std::string digest;
        if (!sha256_file(source, &S.disc_cancel, digest)) return;
        // Written under a pending name and renamed: a reader sees the whole
        // digest or no sidecar, never a partial line.
        const std::string pending = target + ".pending";
        std::FILE* f = open_file(pending, "wb");
        if (!f) return;
        const bool written = std::fprintf(f, "%s\n", digest.c_str()) == 65;
        if (std::fclose(f) != 0 || !written || !replace_file(pending, target)) {
            std::error_code ignored;
            fs::remove(from_utf8(pending), ignored);
            std::fprintf(stderr, "[session-record] cannot write %s\n", target.c_str());
        }
    });
}
extern "C" bool gcn_session_verify_disc(const char* disc) {
    if (S.mode != Mode::Play) return true;
    const std::string sidecar = utf8(from_utf8(S.dir) / "disc.sha256");
    std::FILE* f = open_file(sidecar, "rb");
    if (!f) {
        std::fprintf(stderr, "[session-replay] warning: the recording has no disc.sha256 (it ended before the "
                     "disc hash finished); only the disc header identity is checked\n");
        return true;
    }
    char want[80] = {0};
    const bool read = std::fgets(want, sizeof want, f) != nullptr;
    std::fclose(f);
    bool wellformed = read && std::strlen(want) >= 64 && (want[64] == '\n' || want[64] == '\r' || !want[64]);
    for (unsigned i = 0; wellformed && i < 64; ++i) wellformed = std::isxdigit(uint8_t(want[i])) != 0;
    if (!wellformed) {
        std::fprintf(stderr, "[session-replay] corrupt recording: disc.sha256 is not one SHA-256 digest\n");
        set_failure(Failure::Corrupt, "disc.sha256 is not one SHA-256 digest");
        return false;
    }
    std::string have;
    if (!disc || !sha256_file(disc, nullptr, have)) {
        std::fprintf(stderr, "[session-replay] refused: cannot hash the disc image\n");
        set_failure(Failure::Refused, "cannot hash the disc image");
        return false;
    }
    if (std::strncmp(want, have.c_str(), 64)) {
        std::fprintf(stderr, "[session-replay] refused: ROM: different disc image (recorded sha256 %.64s, this "
                     "disc %s)\n", want, have.c_str());
        set_failure(Failure::Refused, "ROM: different disc image (recorded sha256 " + std::string(want).substr(0, 64) +
                    ", this disc " + have + ")");
        return false;
    }
    std::fprintf(stderr, "[session-replay] disc sha256 %s matches the recording\n", have.c_str());
    return true;
}
