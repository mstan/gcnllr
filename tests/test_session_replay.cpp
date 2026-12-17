// SPDX-License-Identifier: MIT
// Gameplay Diagnostics session contract over a stub machine; no game data.
// Ported from snesrecomp runner/tests/diagnostics (record/playback,
// divergence, identity rejection, interrupted final input, CRLF tolerance)
// and extended for the GameCube session: rows only on change, title-tick
// admissions, recorded view and mouse values, card/SRAM media volatility,
// the per-session byte cap and a blocked writer.
#include "session_replay.h"
#include <atomic>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
namespace fs = std::filesystem;

static int failures = 0;
#define CHECK(x) do { if (!(x)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); ++failures; } } while (0)
#define REQUIRE(x) do { if (!(x)) { std::fprintf(stderr, "FATAL %s:%d: %s\n", __FILE__, __LINE__, #x); std::exit(1); } } while (0)

// ── Stub machine: state depends only on its inputs ─────────────────────
enum { MEM1 = 3u << 20, ARAM = 1u << 20 };
struct Machine {
    std::vector<uint8_t> mem1 = std::vector<uint8_t>(MEM1), aram = std::vector<uint8_t>(ARAM);
    uint64_t cpu[8] = {};
    uint64_t cycles = 0, field = 0;
    GcnSessionInput si{};
    GcnSessionView view{};
    std::vector<uint8_t> card; // the volatile card the "guest" writes
    bool quit = false;
};

// One retail draw as the native GX service reports it: decide, then drawn.
// choice draws (specialized, general path can draw) by default; the general
// path draws whatever is requested unless `refused` names why it could not.
static GcnSessionRenderDraw make_draw(uint64_t pipeline, int ready, bool specialized = true, uint32_t refusal = 0) {
    GcnSessionRenderDraw d{};
    d.pipeline = specialized ? pipeline : 0;
    d.refusal = refusal;
    d.specialized = specialized;
    d.ready = uint8_t(specialized && ready);
    d.choice = uint8_t(specialized && refusal == 0);
    return d;
}
static int render_draw_as(GcnSessionRenderDraw d, uint64_t field, uint32_t refused = 0, bool host = false) {
    const int answer = gcn_session_render_decide(&d, field);
    // The core's requested path: the answer for a choice draw; otherwise
    // specialized when it exists and the general path cannot draw it.
    const bool specialized = d.choice ? answer != 0 : d.specialized && d.refusal != 0;
    d.requested = specialized ? GCN_SESSION_PATH_SPECIALIZED : GCN_SESSION_PATH_GENERAL;
    d.drawn = d.requested;
    if (refused && !specialized) {
        d.refusal = refused; d.host_refusal = host;
        d.drawn = d.specialized ? GCN_SESSION_PATH_SPECIALIZED : GCN_SESSION_PATH_SKIPPED;
    }
    gcn_session_render_drawn(&d, field);
    return answer;
}
static int render_draw(uint64_t pipeline, int ready, uint64_t field) {
    return render_draw_as(make_draw(pipeline, ready), field);
}

static GcnSessionInput live_input(uint64_t field, bool scrambled) {
    GcnSessionInput in{};
    in.connected = field < 300 ? 1u : 3u; // hot-plug port 2 at field 300
    for (unsigned p = 0; p < GCN_SESSION_PORTS; ++p) {
        GcnSessionPad& pad = in.port[p];
        pad = {0, 128, 128, 128, 128, 0, 0};
        if (!(in.connected & (1u << p))) continue;
        const uint64_t phase = (field / 7) + p * 13; // changes every 7 fields
        pad.buttons = uint16_t((phase * 0x9e37u) & 0x1f7fu);
        pad.stick_x = uint8_t(128 + int(phase % 50) - 25);
        pad.stick_y = uint8_t(128 - int(phase % 31));
        pad.trigger_l = uint8_t(phase * 3);
    }
    if (scrambled) for (auto& pad : in.port) pad.buttons ^= 0x1234u;
    return in;
}
static GcnSessionView live_view(uint64_t field, bool scrambled) {
    if (scrambled) return {1, 333, 777};
    return field < 200 ? GcnSessionView{0, 0, 0} : field < 400 ? GcnSessionView{1, 1920, 1080}
                                                                 : GcnSessionView{1, 2560, 1080};
}

// One field: edge digest, view latch, field admission, then guest work
// with a title-tick admission and a mouse read every few fields.
static bool step(Machine& m, bool scrambled, uint64_t diverge_at = 0, bool skip_ticks = false) {
    GcnSessionDigest d{};
    d.cycles = m.cycles;
    d.cpu = gcn_session_hash(m.cpu, sizeof m.cpu, m.cycles);
    d.devices = gcn_session_hash(&m.si, sizeof m.si, 0);
    d.mem1 = {m.mem1.data(), m.mem1.size()};
    d.aram = {m.aram.data(), m.aram.size()};
    if (!gcn_session_field(m.field, &d)) return false;
    GcnSessionView view = live_view(m.field, scrambled);
    if (!gcn_session_view(m.field, &view)) return false;
    m.view = view;
    GcnSessionInput in = live_input(m.field, scrambled);
    if (!gcn_session_admit('F', m.field, m.cycles, &in)) return false;
    m.si = in;
    // Guest work for the field.
    uint64_t seed = m.cycles * 0x9e3779b97f4a7c15ull ^ m.view.width * 31u;
    for (unsigned p = 0; p < 4; ++p) seed ^= uint64_t(m.si.port[p].buttons) << (p * 16) ^ m.si.port[p].stick_x;
    if (diverge_at && m.field == diverge_at) seed ^= 1; // a nondeterministic guest
    for (unsigned i = 0; i < 64; ++i) m.mem1[(seed + i * 40961u) % MEM1] += uint8_t(seed >> (i % 56));
    m.aram[(seed >> 7) % ARAM] ^= uint8_t(seed);
    m.cpu[0] += seed; m.cpu[1] = seed; m.cpu[2] += m.si.connected;
    if (m.field % 3 == 1 && !skip_ticks) {  // skip_ticks: a build that never reaches the title tick
        GcnSessionInput tick = in;
        tick.port[0].trigger_r = uint8_t(m.field / 9); // a title-tick change
        if (scrambled) tick.port[0].trigger_r ^= 0x55;
        if (!gcn_session_admit('P', m.field, m.cycles + 1000, &tick)) return false;
        m.si = tick;
        m.cpu[3] += tick.port[0].trigger_r;
    }
    if (m.field % 5 == 2) {
        bool present = !scrambled && m.field > 50;
        GcnSessionMouse mouse{float(m.field % 11) * 0.25f, -0.5f, 0.f, int32_t(m.field % 3) - 1, uint32_t(m.field & 1)};
        if (!gcn_session_mouse(m.field, 0, &present, &mouse)) return false;
        if (present) m.cpu[4] += uint64_t(mouse.yaw * 4.f) + uint64_t(mouse.visor_step + 1);
    }
    if (!m.card.empty() && m.field % 50 == 10) m.card[m.field % m.card.size()] ^= 0xa5; // guest save write
    m.cycles += 8100000 + (m.cpu[1] & 0xff);
    ++m.field;
    return true;
}

static std::vector<GcnSessionHeaderLine> header(const char* build = "1.0 engine", const char* gpu = "Test GPU 1") {
    static std::string b, g;
    b = build; g = gpu;
    return {{"BUILD", b.c_str(), GCN_SESSION_REQUIRED, "different runtime build; replay with the recording's exact executable"},
            {"ROM", "GALE01 2 1459978240", GCN_SESSION_REQUIRED, "different disc image"},
            {"MODS", "0123456789abcdef", GCN_SESSION_REQUIRED, "different guest-affecting settings"},
            {"RECORDS", "IKVHTSEX", GCN_SESSION_REQUIRED, "different replay record layout"},
            {"GPU", g.c_str(), GCN_SESSION_WARNING, "different GPU or driver"},
            {"HOST", "test", GCN_SESSION_INFO, nullptr}};
}

static std::string read_text(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream s; s << in.rdbuf(); return s.str();
}
static size_t count_rows(const std::string& text, char tag) {
    size_t n = 0, at = 0;
    while ((at = text.find(std::string("\n") + tag + ' ', at)) != std::string::npos) { ++n; ++at; }
    return n;
}
static bool result_has(const fs::path& reports, const std::string& fragment) {
    const std::string text = read_text(reports / "replay-result.json");
    const bool found = text.find(fragment) != std::string::npos;
    if (!found) std::fprintf(stderr, "replay-result.json in %s lacks %s:\n%s\n", reports.string().c_str(),
                             fragment.c_str(), text.c_str());
    return found;
}
static uint64_t file_hash(const fs::path& p) {
    const std::string bytes = read_text(p);
    return gcn_session_hash(bytes.data(), bytes.size(), 0);
}

struct Media {
    std::vector<uint8_t> card;
    GcnSessionMedia media{};
};
// The runtime's firmware loads the card and SRAM files; the session copies
// the bytes it actually opened.
static Media load_media(const fs::path& card_file) {
    Media m;
    m.card.resize(fs::file_size(card_file));
    std::ifstream in(card_file, std::ios::binary);
    in.read(reinterpret_cast<char*>(m.card.data()), std::streamsize(m.card.size()));
    for (unsigned i = 0; i < 64; ++i) m.media.sram[i] = uint8_t(i * 7 + 1);
    m.media.rtc_counter = 0x2a0b1c3d; m.media.rtc_running = 1;
    m.media.card[0] = {m.card.data(), uint32_t(m.card.size())};
    return m;
}

static fs::path record(const fs::path& dir, uint64_t fields, const GcnSessionOptions& options,
                       const GcnSessionMedia* media, const char* build = "1.0 engine") {
    const auto lines = header(build);
    REQUIRE(gcn_session_record_begin(dir.string().c_str(), lines.data(), lines.size(), media, &options));
    Machine m;
    for (uint64_t f = 0; f < fields; ++f) REQUIRE(step(m, false));
    gcn_session_close(m.field, m.cycles);
    return dir / "session.replay";
}

struct Replay { int code; uint64_t fields; bool finished, failed; GcnSessionMedia media; };
// stop_after: the host stops the replay (window closed) after that many
// fields; suspend_at: a development intervention at that field.
static Replay replay(const fs::path& dir, const fs::path& reports, const char* build = "1.0 engine",
                     const char* gpu = "Test GPU 1", GcnSessionOptions options = {}, uint64_t diverge_at = 0,
                     uint64_t stop_after = 0, uint64_t suspend_at = 0) {
    fs::create_directories(reports);
    const std::string report_dir = reports.string();
    options.report_directory = report_dir.c_str();
    const auto lines = header(build, gpu);
    Replay r{};
    if (!gcn_session_replay_begin(dir.string().c_str(), lines.data(), lines.size(), &options, &r.media)) {
        r.code = gcn_session_exit_code(0); r.failed = true;
        gcn_session_close(0, 0);
        return r;
    }
    Machine m;
    if (r.media.card[0].data) m.card.assign(r.media.card[0].data, r.media.card[0].data + r.media.card[0].size);
    while ((!stop_after || m.field < stop_after) && step(m, true, diverge_at))
        if (suspend_at && m.field == suspend_at) gcn_session_suspend("development guest RAM write");
    r.fields = m.field;
    r.finished = gcn_session_finished();
    r.failed = gcn_session_failed();
    gcn_session_close(m.field, m.cycles);
    r.code = gcn_session_exit_code(0);
    return r;
}

int main(int argc, char** argv) {
    const fs::path work = argc > 1 ? fs::path(argv[1]) : fs::current_path() / "session-replay-test";
    std::error_code ignored;
    fs::remove_all(work, ignored);
    fs::create_directories(work);

    // Owner media: a card and SRAM image that must never change.
    const fs::path card_file = work / "MemoryCardA.raw";
    {
        std::ofstream out(card_file, std::ios::binary);
        for (unsigned i = 0; i < 512u * 1024u; ++i) out.put(char(i % 251 == 0 ? i / 251 : 0xff));
    }
    const uint64_t card_before = file_hash(card_file);
    Media media = load_media(card_file);

    // 1. Round trip: every field verified, rows only on change, media back.
    GcnSessionOptions record_options{};
    const fs::path base = work / "base";
    const fs::path text_path = record(base, 600, record_options, &media.media);
    const std::string text = read_text(text_path);
    CHECK(text.rfind("GCNREPLAY 3\nBUILD 1.0 engine\nROM GALE01 2 1459978240\n", 0) == 0);
    CHECK(text.find("\nCARDA image 524288 ") != std::string::npos);
    CHECK(text.find("\nCARDB none\n") != std::string::npos);
    CHECK(text.find("\nRTC 2a0b1c3d 1\n") != std::string::npos);
    CHECK(text.find("\nS 0 ") != std::string::npos);
    CHECK(count_rows(text, 'H') == 600);
    // 600 field admissions + 200 title-tick admissions; rows only on change.
    const size_t inputs = count_rows(text, 'I');
    CHECK(inputs > 80 && inputs < 800);
    CHECK(count_rows(text, 'V') == 3);
    CHECK(count_rows(text, 'K') > 10 && count_rows(text, 'K') <= 120);
    CHECK(text.find("\nE 600 ") != std::string::npos);
    const Replay ok = replay(base, work / "reports-ok");
    CHECK(ok.code == 0 && ok.finished && !ok.failed && ok.fields == 600);
    CHECK(ok.media.card[0].size == media.card.size());
    CHECK(ok.media.rtc_counter == 0x2a0b1c3d && ok.media.rtc_running == 1 && ok.media.sram[5] == 36);
    CHECK(result_has(work / "reports-ok", "\"outcome\": \"complete\""));
    CHECK(result_has(work / "reports-ok", "\"reached_end\": true"));
    CHECK(result_has(work / "reports-ok", "\"verdict_exit_code\": 0"));
    // Card/SRAM volatility: the replay wrote its volatile copy, never the file.
    CHECK(file_hash(card_file) == card_before);

    // 1b. Unchanged input writes exactly one row however often it is admitted.
    {
        const fs::path steady = work / "steady";
        const auto lines = header();
        GcnSessionOptions o{};
        REQUIRE(gcn_session_record_begin(steady.string().c_str(), lines.data(), lines.size(), &media.media, &o));
        GcnSessionInput in = live_input(0, false);
        GcnSessionView view{1, 1280, 720};
        for (uint64_t f = 0; f < 100; ++f) {
            GcnSessionInput copy = in;
            REQUIRE(gcn_session_admit('F', f, f * 1000, &copy));
            REQUIRE(gcn_session_view(f, &view));
        }
        gcn_session_close(100, 100000);
        const std::string t = read_text(steady / "session.replay");
        CHECK(count_rows(t, 'I') == 1 && count_rows(t, 'V') == 1);
    }

    // 2. Replay twice more, and an editor's CRLF copy, all identical.
    const Replay again = replay(base, work / "reports-again");
    CHECK(again.code == 0 && again.fields == 600);
    {
        const fs::path crlf = work / "crlf";
        fs::create_directories(crlf);
        std::string converted;
        for (char c : text) { if (c == '\n') converted += '\r'; converted += c; }
        std::ofstream(crlf / "session.replay", std::ios::binary) << converted;
        fs::copy_file(base / "session.replay.state", crlf / "session.replay.state");
        const Replay r = replay(crlf, work / "reports-crlf");
        CHECK(r.code == 0 && r.fields == 600);
    }

    // 3. Divergence: a nondeterministic guest at field 250.
    const Replay bad = replay(base, work / "reports-bad", "1.0 engine", "Test GPU 1", {}, 250);
    CHECK(bad.code == 2 && bad.failed);
    const std::string report = read_text(work / "reports-bad" / "replay-divergence.json");
    CHECK(report.find("\"field\": 251") != std::string::npos); // the edge after the guest diverged
    CHECK(report.find("\"name\": \"cycles\"") != std::string::npos || report.find("\"name\": \"cpu\"") != std::string::npos);
    CHECK(report.find("\"mem1_blocks\": [\"") != std::string::npos);
    CHECK(report.find("\"aram_blocks\": [\"") != std::string::npos);
    CHECK(result_has(work / "reports-bad", "\"outcome\": \"diverged\""));

    // 4. Identity: a different build is refused with its reason; a different
    // GPU is a warning only.
    const Replay other = replay(base, work / "reports-build", "0.9 engine");
    CHECK(other.code == 2 && other.failed && other.fields == 0);
    // A refusal is reported as refused, never as a divergence.
    CHECK(result_has(work / "reports-build", "\"outcome\": \"refused\""));
    CHECK(result_has(work / "reports-build", "BUILD: different runtime build"));
    CHECK(!fs::exists(work / "reports-build" / "replay-divergence.json"));
    const Replay gpu = replay(base, work / "reports-gpu", "1.0 engine", "Other GPU 2");
    CHECK(gpu.code == 0 && gpu.fields == 600);
    // Damaged card blob.
    {
        const fs::path damaged = work / "damaged";
        fs::create_directories(damaged);
        fs::copy_file(base / "session.replay", damaged / "session.replay");
        std::string blob = read_text(base / "session.replay.state");
        blob[blob.size() / 2] ^= 0x40;
        std::ofstream(damaged / "session.replay.state", std::ios::binary) << blob;
        const Replay r = replay(damaged, work / "reports-damaged");
        CHECK(r.code == 2 && r.fields == 0);
        CHECK(result_has(work / "reports-damaged", "\"outcome\": \"corrupt\""));
    }

    // 5. Truncated tail: a crash mid-row replays through the last complete row.
    {
        const fs::path cut = work / "truncated";
        fs::create_directories(cut);
        const size_t at = text.find("\nH 400 ");
        REQUIRE(at != std::string::npos);
        std::ofstream(cut / "session.replay", std::ios::binary) << text.substr(0, at + 9); // "\nH 400 12"
        fs::copy_file(base / "session.replay.state", cut / "session.replay.state");
        const Replay r = replay(cut, work / "reports-truncated");
        CHECK(r.code == 0 && r.finished && !r.failed && r.fields == 400);
        const std::string result = read_text(work / "reports-truncated" / "replay-result.json");
        CHECK(result.find("\"truncated\": true") != std::string::npos);
        CHECK(result.find("\"fields_verified\": 400") != std::string::npos);
    }

    // 5b. A line longer than any record, ended by '\n' before the end of the
    // file, is a damaged recording: refused as corrupt, never treated as a
    // crash-truncated tail. Only an unterminated final line at the real end
    // is truncation, whatever its length.
    {
        const std::string longline(3 * 1024, 'T');
        const size_t at = text.find("\nH 300 ");
        REQUIRE(at != std::string::npos);
        const fs::path damaged = work / "overlong";
        fs::create_directories(damaged);
        std::ofstream(damaged / "session.replay", std::ios::binary)
            << text.substr(0, at + 1) << "T " << longline << "\n" << text.substr(at + 1);
        fs::copy_file(base / "session.replay.state", damaged / "session.replay.state");
        const Replay r = replay(damaged, work / "reports-overlong");
        // The render-path scan reads every line before the first field, with
        // the same reader as playback, so the recording is refused at once.
        CHECK(r.code == 2 && r.failed && !r.finished && r.fields == 0);
        CHECK(result_has(work / "reports-overlong", "\"outcome\": \"corrupt\""));
        CHECK(result_has(work / "reports-overlong", "\"truncated\": false"));
        const fs::path tail = work / "overlong-tail";
        fs::create_directories(tail);
        std::ofstream(tail / "session.replay", std::ios::binary) << text.substr(0, at + 1) << "H 300 " << longline;
        fs::copy_file(base / "session.replay.state", tail / "session.replay.state");
        const Replay t = replay(tail, work / "reports-overlong-tail");
        CHECK(t.code == 0 && t.finished && !t.failed && t.fields == 300);
        CHECK(result_has(work / "reports-overlong-tail", "\"truncated\": true"));
    }

    // 6. Until-field and paced-from-field.
    {
        GcnSessionOptions o{}; o.until_field = 120; o.paced_from_field = 100;
        const Replay r = replay(base, work / "reports-until", "1.0 engine", "Test GPU 1", o);
        CHECK(r.code == 0 && r.fields == 120);
    }

    // 7. Full digest recording; replay compares MEM1/ARAM in full.
    {
        GcnSessionOptions o{}; o.verify_full = true;
        const fs::path full = work / "full";
        const std::string t = read_text(record(full, 200, o, &media.media));
        CHECK(t.find("\nDIGEST full\n") != std::string::npos && t.find(" M:") != std::string::npos);
        const Replay r = replay(full, work / "reports-full");
        CHECK(r.code == 0 && r.fields == 200);
        GcnSessionOptions v{}; v.verify_full = true;
        const Replay log = replay(base, work / "reports-full-log", "1.0 engine", "Test GPU 1", v);
        CHECK(log.code == 0 && fs::file_size(work / "reports-full-log" / "replay-full.log") > 600u * 40u);
    }

    // 8. Per-session cap: one message, an X row, never a stall, replayable.
    {
        GcnSessionOptions o{}; o.byte_cap = 40u * 1024u;
        const fs::path capped = work / "capped";
        const auto lines = header();
        REQUIRE(gcn_session_record_begin(capped.string().c_str(), lines.data(), lines.size(), &media.media, &o));
        Machine m;
        for (int f = 0; f < 600; ++f) REQUIRE(step(m, false));
        CHECK(!gcn_session_active());
        gcn_session_close(m.field, m.cycles);
        const std::string t = read_text(capped / "session.replay");
        CHECK(t.find("\nX ") != std::string::npos && t.find(" cap per-session cap of 40960 bytes reached") != std::string::npos);
        const Replay r = replay(capped, work / "reports-capped");
        CHECK(r.code == 0 && r.finished && r.fields > 50 && r.fields < 600);
        // Everything the recording holds verified; it says it stopped early.
        CHECK(result_has(work / "reports-capped", "\"outcome\": \"complete\""));
        CHECK(result_has(work / "reports-capped", "\"recording_stopped_early\": true"));
        CHECK(result_has(work / "reports-capped", "\"truncated\": true"));
        CHECK(result_has(work / "reports-capped", "\"recording_stop\": \"cap: per-session cap"));
    }

    // 9. Blocked worker: the bounded queue fills, recording stops, the game
    // thread never waits for the disk.
    {
#ifdef _WIN32
        _putenv_s("RECOMP_DIAGNOSTICS_TEST_WRITER_START_DELAY_US", "3000000");
#else
        setenv("RECOMP_DIAGNOSTICS_TEST_WRITER_START_DELAY_US", "3000000", 1);
#endif
        GcnSessionOptions o{}; o.queue_bytes = 16u * 1024u;
        const fs::path blocked = work / "blocked";
        const auto lines = header();
        REQUIRE(gcn_session_record_begin(blocked.string().c_str(), lines.data(), lines.size(), &media.media, &o));
        Machine m;
        const auto begin = std::chrono::steady_clock::now();
        for (int f = 0; f < 600; ++f) REQUIRE(step(m, false));
        const auto elapsed = std::chrono::steady_clock::now() - begin;
        CHECK(!gcn_session_active());
        CHECK(elapsed < std::chrono::milliseconds(1500)); // the worker sleeps 3 s; producers did not wait
        gcn_session_close(m.field, m.cycles);
#ifdef _WIN32
        _putenv_s("RECOMP_DIAGNOSTICS_TEST_WRITER_START_DELAY_US", "");
#else
        unsetenv("RECOMP_DIAGNOSTICS_TEST_WRITER_START_DELAY_US");
#endif
        const Replay r = replay(blocked, work / "reports-blocked");
        CHECK(r.code == 0 && r.finished && r.fields < 600);
        CHECK(result_has(work / "reports-blocked", "\"truncated\": true"));
    }

    // 10. Disc identity sidecar.
    {
        const fs::path disc = work / "disc.iso";
        { std::ofstream out(disc, std::ios::binary); for (int i = 0; i < 300000; ++i) out.put(char(i));
          out.seekp(0x1c); out.write("\xc2\x33\x9f\x3d", 4); }
        const fs::path rec = work / "disc-record";
        const auto lines = header();
        GcnSessionOptions o{};
        REQUIRE(gcn_session_record_begin(rec.string().c_str(), lines.data(), lines.size(), &media.media, &o));
        gcn_session_hash_disc_async(disc.string().c_str());
        Machine m;
        for (int f = 0; f < 30; ++f) REQUIRE(step(m, false));
        for (int i = 0; i < 200 && !fs::exists(rec / "disc.sha256"); ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        gcn_session_close(m.field, m.cycles);
        // SHA-256 of bytes i % 256 for i < 300000 with GameCube magic at 0x1c (Python hashlib).
        CHECK(read_text(rec / "disc.sha256") ==
              "6c60c49fd6a021062836bf96ce7a37665c5703f0e8ed1e0c81c1a2e9fe8bbcaa\n");
        CHECK(!fs::exists(rec / "disc.sha256.pending"));  // written under a pending name, then renamed
        const auto lines2 = header();
        GcnSessionOptions p{}; const std::string reports = (work / "reports-disc").string(); p.report_directory = reports.c_str();
        fs::create_directories(work / "reports-disc");
        GcnSessionMedia out{};
        REQUIRE(gcn_session_replay_begin(rec.string().c_str(), lines2.data(), lines2.size(), &p, &out));
        CHECK(gcn_session_verify_disc(disc.string().c_str()));
        gcn_session_close(0, 0);
        const fs::path other_disc = work / "other.iso";
        { std::ofstream out2(other_disc, std::ios::binary); out2 << "not the disc"; out2.seekp(0x1c); out2.write("\xc2\x33\x9f\x3d", 4);
          out2.seekp(4095); out2.put(0); }
        REQUIRE(gcn_session_replay_begin(rec.string().c_str(), lines2.data(), lines2.size(), &p, &out));
        CHECK(!gcn_session_verify_disc(other_disc.string().c_str()));
        CHECK(gcn_session_exit_code(0) == 2);
        gcn_session_close(0, 0);
        // A damaged sidecar is a corrupt recording, not a different disc.
        const std::string good = read_text(rec / "disc.sha256");
        std::ofstream(rec / "disc.sha256", std::ios::binary) << good.substr(0, 40);
        REQUIRE(gcn_session_replay_begin(rec.string().c_str(), lines2.data(), lines2.size(), &p, &out));
        CHECK(!gcn_session_verify_disc(disc.string().c_str()));
        gcn_session_close(0, 0);
        CHECK(gcn_session_exit_code(0) == 2);
        CHECK(result_has(work / "reports-disc", "\"outcome\": \"corrupt\""));
        std::ofstream(rec / "disc.sha256", std::ios::binary) << good;
    }

    // 11. Renderer path: the start set and the first specialized draw of every
    // other pipeline are recorded; playback repeats them whatever this run has
    // compiled. Draws come from a translation thread, as with a FIFO worker.
    {
        // Five draws per field that may use the general fallback.
        // A, B and 0 are usable at start; C compiles by field 10, D by field
        // 25; E never compiles in the recording.
        const uint64_t A = 0xa1, B = 0xb2, C = 0xc3, D = 0xd4, E = 0xe5;
        const uint64_t order[5] = {A, C, E, D, 0};
        auto recorded_ready = [&](uint64_t field, uint64_t p) {
            return p == C ? field >= 10 : p == D ? field >= 25 : p != E;
        };
        // One field of draws on a separate thread; returns each decision.
        auto draw_field = [&](uint64_t field, int ready_mode, uint64_t swap_from_draw, std::vector<int>& use,
                              std::vector<int>& ready) {
            std::thread translator([&] {
                for (unsigned i = 0; i < 5; ++i) {
                    uint64_t p = order[i];
                    if (swap_from_draw && field * 5 + i + 1 == swap_from_draw) p = 0x77;  // a different pipeline
                    const int r = ready_mode < 0 ? int(recorded_ready(field, p)) : ready_mode;
                    ready.push_back(r);
                    use.push_back(render_draw(p, r, field));
                }
            });
            translator.join();
        };
        const uint64_t start[3] = {B, A, 0};
        gcn_session_render_start(start, 3, nullptr);
        const fs::path rec = work / "render-record";
        const auto lines = header();
        GcnSessionOptions o{};
        REQUIRE(gcn_session_record_begin(rec.string().c_str(), lines.data(), lines.size(), &media.media, &o));
        Machine m;
        bool host_only = true;
        for (int f = 0; f < 40; ++f) {
            REQUIRE(step(m, false));
            std::vector<int> use, ready;
            draw_field(m.field - 1, -1, 0, use, ready);
            host_only = host_only && use == ready;  // recording never changes the live choice
        }
        CHECK(host_only);
        CHECK(gcn_session_stats().render_draws == 200 && gcn_session_stats().render_transitions == 2);
        gcn_session_close(m.field, m.cycles);
        const std::string text = read_text(rec / "session.replay");
        CHECK(text.find("\nRSTART 3 ") != std::string::npos);
        CHECK(count_rows(text, 'R') == 2);
        // C first drawn specialized at field 10 (draw 10*5+2), D at field 25.
        CHECK(text.find("\nR 52 00000000000000c3 10\n") != std::string::npos);
        CHECK(text.find("\nR 129 00000000000000d4 25\n") != std::string::npos);
        CHECK(count_rows(text, 'S') == 2);  // card A + the start set

        // Playback with this run's readiness all different from the recording:
        // ready_mode 1 = a warm cache (everything compiled), 0 = an empty one.
        for (const int ready_mode : {1, 0}) {
            const fs::path reports = work / (ready_mode ? "reports-render-warm" : "reports-render-empty");
            fs::create_directories(reports);
            GcnSessionOptions p{}; const std::string report_dir = reports.string(); p.report_directory = report_dir.c_str();
            GcnSessionMedia out{};
            REQUIRE(gcn_session_replay_begin(rec.string().c_str(), lines.data(), lines.size(), &p, &out));
            Machine r;
            if (out.card[0].data) r.card.assign(out.card[0].data, out.card[0].data + out.card[0].size);
            bool follows = true;
            while (step(r, true)) {
                std::vector<int> use, ready;
                const uint64_t field = r.field - 1;
                draw_field(field, ready_mode, 0, use, ready);
                for (unsigned i = 0; i < 5; ++i)
                    follows = follows && use[i] == int(recorded_ready(field, order[i]));
            }
            CHECK(follows);  // fallback before the recorded draw, specialized from it, E never
            CHECK(gcn_session_finished() && !gcn_session_failed());
            const GcnSessionStats s = gcn_session_stats();
            CHECK(s.render_transitions == 2);
            // Blocking switches: draws chosen specialized before this run compiled them.
            CHECK(ready_mode ? s.render_waits == 0 : s.render_waits == 40 * 2 + 30 + 15);
            gcn_session_close(r.field, r.cycles);
            const std::string result = read_text(reports / "replay-result.json");
            CHECK(result.find("\"render_switches\": 2") != std::string::npos);
            CHECK(result.find("\"outcome\": \"complete\"") != std::string::npos);
        }

        // The renderer-path scan reads lines exactly as playback does: an
        // overlong line refuses the recording before the first field.
        {
            const fs::path damaged = work / "render-overlong";
            fs::create_directories(damaged);
            const size_t at = text.find("\nR 129 ");
            REQUIRE(at != std::string::npos);
            std::ofstream(damaged / "session.replay", std::ios::binary)
                << text.substr(0, at + 1) << "R " << std::string(2048, '1') << "\n" << text.substr(at + 1);
            fs::copy_file(rec / "session.replay.state", damaged / "session.replay.state");
            const fs::path reports = work / "reports-render-overlong";
            fs::create_directories(reports);
            GcnSessionOptions p{}; const std::string report_dir = reports.string(); p.report_directory = report_dir.c_str();
            GcnSessionMedia out{};
            CHECK(!gcn_session_replay_begin(damaged.string().c_str(), lines.data(), lines.size(), &p, &out));
            gcn_session_close(0, 0);
            CHECK(gcn_session_exit_code(0) == 2);
            CHECK(result_has(reports, "\"outcome\": \"corrupt\""));
        }

        // A different pipeline at a recorded switch is a divergence at the next
        // field edge, named render-path.
        {
            const fs::path reports = work / "reports-render-diverged";
            fs::create_directories(reports);
            GcnSessionOptions p{}; const std::string report_dir = reports.string(); p.report_directory = report_dir.c_str();
            GcnSessionMedia out{};
            REQUIRE(gcn_session_replay_begin(rec.string().c_str(), lines.data(), lines.size(), &p, &out));
            Machine r;
            if (out.card[0].data) r.card.assign(out.card[0].data, out.card[0].data + out.card[0].size);
            while (step(r, true)) {
                std::vector<int> use, ready;
                draw_field(r.field - 1, 1, 52, use, ready);
            }
            CHECK(gcn_session_failed() && r.field == 11);
            gcn_session_close(r.field, r.cycles);
            CHECK(gcn_session_exit_code(0) == 2);
            const std::string report = read_text(reports / "replay-divergence.json");
            CHECK(report.find("\"name\": \"render-path\"") != std::string::npos);
            CHECK(report.find("\"field\": 11") != std::string::npos);
            CHECK(report.find("00000000000000c3 at draw 52") != std::string::npos);
        }

        // A recording without a start set: playback warns and readiness decides.
        {
            const fs::path rec2 = work / "render-record-none";
            REQUIRE(gcn_session_record_begin(rec2.string().c_str(), lines.data(), lines.size(), &media.media, &o));
            CHECK(render_draw(C, 0, 0) == 0 && render_draw(C, 1, 0) == 1);
            gcn_session_close(0, 0);
            const std::string t = read_text(rec2 / "session.replay");
            CHECK(t.find("\nRSTART none not-captured\n") != std::string::npos && count_rows(t, 'R') == 0);
            gcn_session_render_start(nullptr, 0, "renderer-blocking");
            const fs::path rec3 = work / "render-record-blocking";
            REQUIRE(gcn_session_record_begin(rec3.string().c_str(), lines.data(), lines.size(), &media.media, &o));
            gcn_session_close(0, 0);
            CHECK(read_text(rec3 / "session.replay").find("\nRSTART none renderer-blocking\n") != std::string::npos);
            GcnSessionOptions p{}; const std::string report_dir = (work / "reports-render-none").string();
            fs::create_directories(report_dir); p.report_directory = report_dir.c_str();
            GcnSessionMedia out{};
            REQUIRE(gcn_session_replay_begin(rec2.string().c_str(), lines.data(), lines.size(), &p, &out));
            CHECK(render_draw(E, 1, 0) == 1 && render_draw(E, 0, 0) == 0);
            gcn_session_close(0, 0);
        }

        // Playback renders with a new, empty cache; a recipe seed is copied in
        // (a speed-up only) and the original is never opened for writing.
        {
            const fs::path seed_file = work / "player-cache" / "manifests" / "seed.db";
            fs::create_directories(seed_file.parent_path());
            { std::ofstream s(seed_file, std::ios::binary); for (int i = 0; i < 70000; ++i) s.put(char(i * 7)); }
            const uint64_t seed_before = file_hash(seed_file);
            const fs::path reports = work / "reports-render-cache";
            fs::create_directories(reports);
            GcnSessionOptions p{}; const std::string report_dir = reports.string(); p.report_directory = report_dir.c_str();
            GcnSessionMedia out{};
            char dir[1024], seed[1024];
            CHECK(gcn_session_render_cache(dir, sizeof dir, seed_file.string().c_str(), seed, sizeof seed) == 0);
            REQUIRE(gcn_session_replay_begin(rec.string().c_str(), lines.data(), lines.size(), &p, &out));
            CHECK(gcn_session_render_cache(dir, sizeof dir, seed_file.string().c_str(), seed, sizeof seed) == 1);
            CHECK(fs::equivalent(fs::path(dir), reports / "render-cache"));
            CHECK(fs::equivalent(fs::path(seed), reports / "render-cache" / "recipe-seed" / "seed.db"));
            CHECK(file_hash(seed) == seed_before);
            size_t entries = 0;
            for (const auto& e : fs::recursive_directory_iterator(dir)) entries += e.is_regular_file();
            CHECK(entries == 1);  // nothing but the copied seed
            CHECK(gcn_session_render_cache(dir, sizeof dir, "", seed, sizeof seed) == 1);
            CHECK(fs::equivalent(fs::path(dir), reports / "render-cache-2") && seed[0] == '\0' && fs::is_empty(dir));
            gcn_session_close(0, 0);
            CHECK(file_hash(seed_file) == seed_before);
        }
    }

    // 12. Inputs-only playback ("does my change alter the simulation?"): a
    // different BUILD is accepted with a warning, recorded inputs and view
    // keep driving the guest by sequence, the first divergence is reported
    // once with per-part counts, playback runs to the end, exit status 3.
    {
        struct Run { int code; uint64_t fields; bool finished, failed, diverged; GcnSessionInput si; GcnSessionView view; };
        auto inputs_only = [&](const fs::path& dir, const fs::path& reports, const char* build, uint64_t diverge_at,
                               bool skip_ticks, bool enabled = true) {
            fs::create_directories(reports);
            const std::string report_dir = reports.string();
            GcnSessionOptions o{}; o.report_directory = report_dir.c_str(); o.inputs_only = enabled;
            const auto lines = header(build);
            Run r{};
            if (!gcn_session_replay_begin(dir.string().c_str(), lines.data(), lines.size(), &o, nullptr)) {
                r.failed = true; r.code = gcn_session_exit_code(0);
                gcn_session_close(0, 0);
                return r;
            }
            Machine m;
            while (step(m, true, diverge_at, skip_ticks)) {}
            r.fields = m.field; r.si = m.si; r.view = m.view;
            r.finished = gcn_session_finished(); r.failed = gcn_session_failed(); r.diverged = gcn_session_diverged();
            gcn_session_close(m.field, m.cycles);
            r.code = gcn_session_exit_code(0);
            return r;
        };
        // The recording's final input: field 599 has no title tick (599 % 3 == 2).
        const GcnSessionInput last = live_input(599, false);
        auto same = [](const GcnSessionInput& a, const GcnSessionInput& b) {
            if (a.connected != b.connected) return false;
            for (unsigned p = 0; p < GCN_SESSION_PORTS; ++p)
                if (std::memcmp(&a.port[p], &b.port[p], sizeof a.port[p])) return false;
            return true;
        };
        // a. Another build, identical simulation: every field verifies, exit 0.
        const Run clean = inputs_only(base, work / "reports-inputs-clean", "2.0 engine", 0, false);
        CHECK(clean.code == 0 && clean.finished && !clean.failed && !clean.diverged && clean.fields == 600);
        const std::string clean_result = read_text(work / "reports-inputs-clean" / "replay-result.json");
        CHECK(clean_result.find("\"outcome\": \"complete\"") != std::string::npos);
        CHECK(clean_result.find("\"inputs_only\": true") != std::string::npos);
        CHECK(clean_result.find("\"divergent_fields\": 0") != std::string::npos);
        CHECK(clean_result.find("\"first_divergence_field\": null") != std::string::npos);
        CHECK(!fs::exists(work / "reports-inputs-clean" / "replay-divergence.json"));
        // Without the option the same build difference is still refused.
        const Run refused = inputs_only(base, work / "reports-inputs-refused", "2.0 engine", 0, false, false);
        CHECK(refused.code == 2 && refused.failed && refused.fields == 0);
        // b. A state divergence at field 250: reported once at the next edge,
        // playback continues to the recording's end with the recorded inputs.
        const Run state = inputs_only(base, work / "reports-inputs-state", "2.0 engine", 250, false);
        CHECK(state.code == 3 && state.finished && !state.failed && state.diverged && state.fields == 600);
        CHECK(same(state.si, last));  // the scrambled live input never reached the guest
        CHECK(state.view.mode == 1 && state.view.width == 2560 && state.view.height == 1080);
        const std::string state_report = read_text(work / "reports-inputs-state" / "replay-divergence.json");
        CHECK(state_report.find("\"field\": 251") != std::string::npos);
        CHECK(state_report.find("\"inputs_only\": true") != std::string::npos);
        const std::string state_result = read_text(work / "reports-inputs-state" / "replay-result.json");
        CHECK(state_result.find("\"outcome\": \"replayed-with-divergence\"") != std::string::npos);
        CHECK(state_result.find("\"first_divergence_field\": 251") != std::string::npos);
        CHECK(state_result.find("\"fields_replayed\": 600") != std::string::npos);
        CHECK(state_result.find("\"divergent_fields\": 349") != std::string::npos);  // fields 251..599
        CHECK(state_result.find("\"fields_verified\": 251") != std::string::npos);
        CHECK(state_result.find("\"cpu\": 349") != std::string::npos);
        // c. A build that skips the title-tick admission: those recorded inputs
        // apply late at the next field edge (counted), never lost.
        const Run late = inputs_only(base, work / "reports-inputs-late", "2.0 engine", 0, true);
        CHECK(late.code == 3 && late.finished && !late.failed && late.diverged && late.fields == 600);
        CHECK(same(late.si, last));
        const std::string late_result = read_text(work / "reports-inputs-late" / "replay-result.json");
        CHECK(late_result.find("\"late_events\": 0") == std::string::npos);
        CHECK(late_result.find("\"events\": ") != std::string::npos);
        // The same build difference without the option stops at the first event.
        const Run strict = inputs_only(base, work / "reports-inputs-strict", "1.0 engine", 0, true, false);
        CHECK(strict.code == 2 && strict.failed && strict.fields < 600);
        // d. A damaged record still stops inputs-only playback.
        {
            const fs::path damaged = work / "inputs-damaged";
            fs::create_directories(damaged);
            std::string t = text;
            const size_t at = t.find("\nH 300 ");
            REQUIRE(at != std::string::npos);
            t.replace(at + 1, 6, "H 300 garbage ");
            std::ofstream(damaged / "session.replay", std::ios::binary) << t;
            fs::copy_file(base / "session.replay.state", damaged / "session.replay.state");
            const Run r = inputs_only(damaged, work / "reports-inputs-damaged", "2.0 engine", 0, false);
            CHECK(r.code == 2 && r.failed && r.fields == 300);
            CHECK(result_has(work / "reports-inputs-damaged", "\"outcome\": \"corrupt\""));
        }
    }

    // 13. A replay that stops before the recording ends is incomplete (exit 4),
    // never "complete": the host closed the window, or a development
    // intervention (which still takes effect) ended verification.
    {
        const Replay stopped = replay(base, work / "reports-stopped", "1.0 engine", "Test GPU 1", {}, 0, 100);
        CHECK(stopped.code == GCN_SESSION_EXIT_INCOMPLETE && !stopped.failed && stopped.fields == 100);
        CHECK(result_has(work / "reports-stopped", "\"outcome\": \"incomplete\""));
        CHECK(result_has(work / "reports-stopped", "\"reached_end\": false"));
        CHECK(result_has(work / "reports-stopped", "\"verdict_exit_code\": 4"));
        CHECK(result_has(work / "reports-stopped", "stopped by the host"));
        const Replay intervened = replay(base, work / "reports-intervened", "1.0 engine", "Test GPU 1", {}, 0, 0, 50);
        CHECK(intervened.code == GCN_SESSION_EXIT_INCOMPLETE && intervened.finished && !intervened.failed);
        CHECK(intervened.fields == 50);
        CHECK(result_has(work / "reports-intervened", "\"outcome\": \"incomplete\""));
        CHECK(result_has(work / "reports-intervened", "development intervention: development guest RAM write"));
        // A host failure keeps its own status; it is not a verdict.
        const fs::path reports = work / "reports-host-failed";
        GcnSessionOptions o{}; const std::string report_dir = reports.string(); o.report_directory = report_dir.c_str();
        fs::create_directories(reports);
        const auto lines = header();
        REQUIRE(gcn_session_replay_begin(base.string().c_str(), lines.data(), lines.size(), &o, nullptr));
        Machine m;
        for (int f = 0; f < 10; ++f) REQUIRE(step(m, true));
        gcn_session_close(m.field, m.cycles);
        CHECK(gcn_session_exit_code(GCN_SESSION_EXIT_HOST_FAILURE) == GCN_SESSION_EXIT_HOST_FAILURE);
        // Inputs-only: a divergence seen before the stop keeps exit 3, and the
        // result says the end was not reached.
        GcnSessionOptions io{}; io.inputs_only = true;
        const Replay partial = replay(base, work / "reports-inputs-stopped", "2.0 engine", "Test GPU 1", io, 250, 400);
        CHECK(partial.code == GCN_SESSION_EXIT_DIVERGED && partial.fields == 400);
        CHECK(result_has(work / "reports-inputs-stopped", "\"outcome\": \"replayed-with-divergence\""));
        CHECK(result_has(work / "reports-inputs-stopped", "\"reached_end\": false"));
    }

    // 14. Identity placeholders never match. A build or disc identity one side
    // could not compute is refused by strict playback, even against another
    // unavailable one; inputs-only warns for BUILD as for any other build.
    {
        const fs::path rec = work / "identity-unavailable";
        record(rec, 30, GcnSessionOptions{}, &media.media, GCN_SESSION_UNAVAILABLE);
        CHECK(read_text(rec / "session.replay").find("\nBUILD unavailable\n") != std::string::npos);
        const Replay both = replay(rec, work / "reports-identity-both", GCN_SESSION_UNAVAILABLE);
        CHECK(both.code == 2 && both.failed && both.fields == 0);
        CHECK(result_has(work / "reports-identity-both", "\"outcome\": \"refused\""));
        CHECK(result_has(work / "reports-identity-both", "identity unavailable"));
        const Replay mine = replay(base, work / "reports-identity-mine", GCN_SESSION_UNAVAILABLE);
        CHECK(mine.code == 2 && mine.failed && mine.fields == 0);
        GcnSessionOptions io{}; io.inputs_only = true;
        const Replay warned = replay(rec, work / "reports-identity-inputs", GCN_SESSION_UNAVAILABLE, "Test GPU 1", io);
        CHECK(warned.code == 0 && warned.finished && warned.fields == 30);
        // A GPU that could not be identified warns only.
        const Replay gpu = replay(base, work / "reports-identity-gpu", "1.0 engine", GCN_SESSION_UNAVAILABLE, {}, 0, 20);
        CHECK(gpu.code == GCN_SESSION_EXIT_INCOMPLETE && !gpu.failed);
        // ROM: unavailable on both sides is refused, in inputs-only playback too.
        auto rom_lines = [](const char* rom) {
            static std::string value;
            value = rom;
            return std::vector<GcnSessionHeaderLine>{
                {"BUILD", "1.0 engine", GCN_SESSION_REQUIRED, "different build"},
                {"ROM", value.c_str(), GCN_SESSION_REQUIRED, "different disc image"}};
        };
        const fs::path rom_rec = work / "identity-rom";
        {
            const auto lines = rom_lines(GCN_SESSION_UNAVAILABLE);
            GcnSessionOptions o{};
            REQUIRE(gcn_session_record_begin(rom_rec.string().c_str(), lines.data(), lines.size(), &media.media, &o));
            gcn_session_close(0, 0);
        }
        for (const bool inputs : {false, true}) {
            const auto lines = rom_lines(GCN_SESSION_UNAVAILABLE);
            GcnSessionOptions o{}; o.inputs_only = inputs;
            const std::string reports = (work / (inputs ? "reports-rom-inputs" : "reports-rom")).string();
            fs::create_directories(reports); o.report_directory = reports.c_str();
            CHECK(!gcn_session_replay_begin(rom_rec.string().c_str(), lines.data(), lines.size(), &o, nullptr));
            gcn_session_close(0, 0);
            CHECK(gcn_session_exit_code(0) == 2);
        }
        // The disc identity reads the header through a UTF-8 path.
        const fs::path disc = work / fs::path(u8"d\u00edsc-\u65e5\u672c.iso");
        {
            std::ofstream out(disc, std::ios::binary);
            out.write("GALE01\0\2", 8);
            for (int i = 0; i < 4088; ++i) out.put(char(i));
            out.seekp(0x1c); out.write("\xc2\x33\x9f\x3d", 4);
        }
        const auto u8 = disc.u8string();
        const std::string disc_utf8(u8.begin(), u8.end());
        char rom[64];
        CHECK(gcn_session_disc_identity(disc_utf8.c_str(), rom, sizeof rom) && !std::strcmp(rom, "GALE01 rev2 4096"));
        CHECK(!gcn_session_disc_identity((disc_utf8 + ".missing").c_str(), rom, sizeof rom));
        char build[96];
        CHECK(gcn_session_build_identity(nullptr, build, sizeof build) && std::strlen(build) == 21);
    }

    // 15. Architectural state digest: little-endian values at their width,
    // folded in fixed 1024-byte blocks, then the length. Padding and host
    // bookkeeping cannot reach it because callers enumerate fields.
    {
        auto digest_u32s = [](const std::vector<uint32_t>& v) {
            GcnSessionDigestBuilder b; gcn_session_digest_begin(&b, 0);
            gcn_session_digest_u32s(&b, v.data(), v.size());
            return gcn_session_digest_end(&b);
        };
        // Known answer from the documented algorithm.
        std::vector<uint32_t> words(517);
        for (size_t i = 0; i < words.size(); ++i) words[i] = uint32_t(i * 0x9e3779b9u);
        std::vector<uint8_t> bytes;
        for (uint32_t w : words) for (unsigned i = 0; i < 4; ++i) bytes.push_back(uint8_t(w >> (8 * i)));
        uint64_t seed = 0;
        size_t at = 0;
        for (; bytes.size() - at > 1024; at += 1024) seed = gcn_session_hash(bytes.data() + at, 1024, seed);
        seed = gcn_session_hash(bytes.data() + at, bytes.size() - at, seed);
        uint8_t length[8];
        for (unsigned i = 0; i < 8; ++i) length[i] = uint8_t(uint64_t(bytes.size()) >> (8 * i));
        const uint64_t expected = gcn_session_hash(length, 8, seed);
        CHECK(digest_u32s(words) == expected);
        // The same byte stream however it is appended.
        GcnSessionDigestBuilder b; gcn_session_digest_begin(&b, 0);
        gcn_session_digest_u8s(&b, bytes.data(), 3);
        gcn_session_digest_u8s(&b, bytes.data() + 3, bytes.size() - 3);
        CHECK(gcn_session_digest_end(&b) == expected);
        // Width and representation are part of the value.
        GcnSessionDigestBuilder narrow; gcn_session_digest_begin(&narrow, 0);
        const uint16_t zero16 = 0; gcn_session_digest_u16s(&narrow, &zero16, 1);
        GcnSessionDigestBuilder wide; gcn_session_digest_begin(&wide, 0); gcn_session_digest_u32(&wide, 0);
        CHECK(gcn_session_digest_end(&narrow) != gcn_session_digest_end(&wide));
        GcnSessionDigestBuilder pz, nz; gcn_session_digest_begin(&pz, 0); gcn_session_digest_begin(&nz, 0);
        const double p0 = 0.0, n0 = -0.0;
        gcn_session_digest_f64s(&pz, &p0, 1); gcn_session_digest_f64s(&nz, &n0, 1);
        CHECK(gcn_session_digest_end(&pz) != gcn_session_digest_end(&nz));
        // A padded host struct: different padding and bookkeeping, same fields,
        // same digest; a different field, a different digest.
        struct Host { uint8_t flag; /* padding */ uint32_t gpr; uint64_t host_counter; bool valid; };
        auto host_digest = [](const Host& h) {
            GcnSessionDigestBuilder d; gcn_session_digest_begin(&d, 0);
            gcn_session_digest_u8(&d, h.flag); gcn_session_digest_u32(&d, h.gpr);
            gcn_session_digest_bools(&d, &h.valid, 1);
            return gcn_session_digest_end(&d);
        };
        Host a, c;
        std::memset(&a, 0x00, sizeof a); std::memset(&c, 0xa5, sizeof c);
        a.flag = c.flag = 7; a.gpr = c.gpr = 0x80001234u; a.valid = c.valid = true;
        a.host_counter = 1; c.host_counter = 99;
        CHECK(std::memcmp(&a, &c, sizeof a) != 0);
        CHECK(host_digest(a) == host_digest(c));
        c.gpr ^= 1;
        CHECK(host_digest(a) != host_digest(c));
    }

    // 16. A format 2 recording (raw-struct digests) is refused with a clear
    // message, in inputs-only playback too.
    {
        const fs::path old = work / "format2";
        fs::create_directories(old);
        std::string t = text;
        t.replace(0, std::strlen("GCNREPLAY 3"), "GCNREPLAY 2");
        std::ofstream(old / "session.replay", std::ios::binary) << t;
        fs::copy_file(base / "session.replay.state", old / "session.replay.state");
        GcnSessionOptions io{}; io.inputs_only = true;
        for (const auto& options : {GcnSessionOptions{}, io}) {
            const fs::path reports = work / (options.inputs_only ? "reports-format2-inputs" : "reports-format2");
            const Replay r = replay(old, reports, "1.0 engine", "Test GPU 1", options);
            CHECK(r.code == 2 && r.failed && r.fields == 0);
            CHECK(result_has(reports, "\"outcome\": \"refused\""));
            CHECK(result_has(reports, "recording format 2 predates format 3"));
        }
    }

    // 17. Without a report directory, playback reports go to a new
    // replay-<id> directory in the recording's sessions directory (where
    // retention bounds them), never the working directory.
    {
        const fs::path sessions = work / "profile" / "sessions";
        const fs::path rec = sessions / "play-1" / "replay";
        record(rec, 20, GcnSessionOptions{}, &media.media);
        const auto lines = header();
        GcnSessionOptions o{};  // no report_directory
        REQUIRE(gcn_session_replay_begin(rec.string().c_str(), lines.data(), lines.size(), &o, nullptr));
        char dir[1024], seed[1024];
        CHECK(gcn_session_render_cache(dir, sizeof dir, "", seed, sizeof seed) == 1);
        Machine m;
        while (step(m, true)) {}
        gcn_session_close(m.field, m.cycles);
        CHECK(gcn_session_exit_code(0) == 0 && m.field == 20);
        size_t replays = 0;
        fs::path made;
        for (const auto& entry : fs::directory_iterator(sessions))
            if (entry.path().filename().string().rfind("replay-", 0) == 0) { ++replays; made = entry.path(); }
        CHECK(replays == 1);
        CHECK(fs::exists(made / "replay-result.json") && fs::is_directory(made / "render-cache"));
        CHECK(fs::equivalent(fs::path(dir), made / "render-cache"));
        CHECK(!fs::exists(fs::current_path() / "replay-result.json"));
        CHECK(!fs::exists(fs::current_path() / "render-cache"));
        // A recording that does not exist creates nothing.
        const fs::path missing = sessions / "play-missing" / "replay";
        CHECK(!gcn_session_replay_begin(missing.string().c_str(), lines.data(), lines.size(), &o, nullptr));
        gcn_session_close(0, 0);
        CHECK(gcn_session_exit_code(0) == 2);
        size_t after = 0;
        for (const auto& entry : fs::directory_iterator(sessions))
            after += entry.path().filename().string().rfind("replay-", 0) == 0;
        CHECK(after == 1 && !fs::exists(sessions / "play-missing"));
    }

    // 18. Shutdown: rows from a translation thread that is still drawing while
    // the session closes are dropped silently; nothing follows E, and no
    // false "stopped" X row is written. A cap reached at a renderer path row
    // names it, and playback reports a truncated recording, not a divergence.
    {
        const fs::path rec = work / "shutdown-race";
        const uint64_t start[1] = {0xa1};
        gcn_session_render_start(start, 1, nullptr);
        const auto lines = header();
        GcnSessionOptions o{};
        REQUIRE(gcn_session_record_begin(rec.string().c_str(), lines.data(), lines.size(), &media.media, &o));
        Machine m;
        for (int f = 0; f < 5; ++f) REQUIRE(step(m, false));
        std::atomic<bool> go{true};
        std::atomic<uint64_t> drawn{0};
        std::thread translator([&] {
            for (uint64_t p = 0x1000; go.load(); ++p) { (void)render_draw(p, 1, 4); ++drawn; }
            for (uint64_t p = 0x900000; p < 0x900100; ++p) (void)render_draw(p, 1, 5);  // after close
        });
        while (drawn.load() < 2000) std::this_thread::yield();
        gcn_session_close(m.field, m.cycles);
        go = false;
        translator.join();
        (void)render_draw(0x777777, 1, 6);  // a late draw on this thread too
        const std::string t = read_text(rec / "session.replay");
        CHECK(t.find("\nX ") == std::string::npos);
        CHECK(t.size() > 2 && t.rfind("\nE 5 ") == t.rfind('\n', t.size() - 2));  // E is the last row
        CHECK(t.find("\nR ") != std::string::npos && t.find("00000000009000") == std::string::npos);
        CHECK(t.find("0000000000777777") == std::string::npos);

        // The cap reached at a renderer path row.
        gcn_session_render_start(start, 1, nullptr);
        const fs::path capped = work / "render-capped";
        GcnSessionOptions c{}; c.byte_cap = 1;  // below the header: the first row reaches it
        REQUIRE(gcn_session_record_begin(capped.string().c_str(), lines.data(), lines.size(), &media.media, &c));
        std::thread draw([] { (void)render_draw(0xc3, 1, 0); });
        draw.join();
        CHECK(!gcn_session_active());
        gcn_session_close(0, 0);
        const std::string ct = read_text(capped / "session.replay");
        CHECK(ct.find("\nX 0 cap per-session cap of 1 bytes reached at a renderer path record "
                      "(R 1 00000000000000c3 0)\n") != std::string::npos);
        CHECK(ct.find("\nE ") == std::string::npos && count_rows(ct, 'R') == 0);
        const Replay r = replay(capped, work / "reports-render-capped");
        CHECK(r.code == 0 && r.finished && !r.failed && r.fields == 0);
        CHECK(result_has(work / "reports-render-capped", "\"outcome\": \"complete\""));
        CHECK(result_has(work / "reports-render-capped", "\"truncated\": true"));
        CHECK(result_has(work / "reports-render-capped", "at a renderer path record"));

        // An intervention ends the recording without truncating it.
        const fs::path stopped = work / "intervention-record";
        REQUIRE(gcn_session_record_begin(stopped.string().c_str(), lines.data(), lines.size(), &media.media, &o));
        Machine im;
        for (int f = 0; f < 10; ++f) REQUIRE(step(im, false));
        gcn_session_suspend("development disc change");
        gcn_session_close(im.field, im.cycles);
        CHECK(read_text(stopped / "session.replay").find("\nX 9 intervention development intervention: "
                                                          "development disc change\n") != std::string::npos);
        const Replay ir = replay(stopped, work / "reports-intervention-record");
        CHECK(ir.code == 0 && ir.fields == 10);
        CHECK(result_has(work / "reports-intervention-record", "\"truncated\": false"));
        CHECK(result_has(work / "reports-intervention-record", "\"recording_stop\": \"intervention: "));
    }

    // 19. Every retail draw reaching pipeline selection is decided and then
    // reported drawn. Ordinals count every decide call (general-only and
    // refused materials too); recording answers readiness unchanged for every
    // draw; a draw whose actual path differs from the requested one is a D
    // row, and playback must repeat it exactly.
    {
        const uint64_t A = 0xa1, B = 0xb2, C = 0xc3, X = 0x5e;
        enum Variation { Same, NoRefusal, ExtraRefusal, OtherReason, SwitchWithoutChoice };
        // One field of draws; returns whether every answer equalled readiness.
        auto draws = [&](uint64_t f, int ready_mode, Variation v) {
            bool host_only = true;
            auto ready_of = [&](bool recorded) { return ready_mode < 0 ? int(recorded) : ready_mode; };
            const uint32_t general_refused = v == ExtraRefusal && f == 8 ? 7u : 0u;
            int a = render_draw_as(make_draw(0, 0, false), f, general_refused);               // general-only
            host_only &= a == 0;
            a = render_draw_as(make_draw(A, ready_of(true)), f);                              // choice
            host_only &= a == ready_of(true);
            a = render_draw_as(make_draw(B, ready_of(true), true, 4), f);                     // guest refusal
            host_only &= a == ready_of(true);
            const bool c_ready = f >= 10;
            if (v == SwitchWithoutChoice && f == 10) a = render_draw_as(make_draw(C, ready_of(c_ready), true, 4), f);
            else a = render_draw_as(make_draw(C, ready_of(c_ready)), f);
            host_only &= a == ready_of(c_ready);
            if (f == 5) {  // not compiled: the general path is requested and refuses it (capacity)
                const uint32_t reason = v == NoRefusal ? 0u : v == OtherReason ? 8u : 7u;
                a = render_draw_as(make_draw(X, ready_of(false)), f, reason);
                host_only &= a == ready_of(false);
            }
            return host_only;
        };
        const uint64_t start[1] = {A};
        gcn_session_render_start(start, 1, nullptr);
        const fs::path rec = work / "render-outcomes";
        const auto lines = header();
        GcnSessionOptions o{};
        REQUIRE(gcn_session_record_begin(rec.string().c_str(), lines.data(), lines.size(), &media.media, &o));
        Machine m;
        bool host_only = true;
        for (int f = 0; f < 30; ++f) { REQUIRE(step(m, false)); host_only &= draws(m.field - 1, -1, Same); }
        CHECK(host_only);
        CHECK(gcn_session_stats().render_draws == 30 * 4 + 1 && gcn_session_stats().render_outcomes == 1);
        gcn_session_close(m.field, m.cycles);
        const std::string t = read_text(rec / "session.replay");
        CHECK(t.find("\nR 45 00000000000000c3 10\n") != std::string::npos);
        CHECK(t.find("\nD 25 000000000000005e 2 1 7 0 5\n") != std::string::npos);
        CHECK(count_rows(t, 'R') == 1 && count_rows(t, 'D') == 1);

        auto play = [&](const char* name, Variation v, GcnSessionOptions p = {}) {
            const fs::path reports = work / name;
            fs::create_directories(reports);
            const std::string report_dir = reports.string(); p.report_directory = report_dir.c_str();
            REQUIRE(gcn_session_replay_begin(rec.string().c_str(), lines.data(), lines.size(), &p, nullptr));
            Machine r;
            while (step(r, true)) (void)draws(r.field - 1, 1, v);
            const uint64_t fields = r.field;
            gcn_session_close(r.field, r.cycles);
            return std::make_pair(gcn_session_exit_code(0), fields);
        };
        const auto same = play("reports-outcomes-same", Same);
        CHECK(same.first == 0 && same.second == 30);
        CHECK(result_has(work / "reports-outcomes-same", "\"render_refused_draws\": 1"));
        CHECK(result_has(work / "reports-outcomes-same", "\"render_switches\": 1"));
        const auto missing = play("reports-outcomes-missing", NoRefusal);
        CHECK(missing.first == 2 && missing.second == 6);  // reported at the next field edge
        CHECK(read_text(work / "reports-outcomes-missing" / "replay-divergence.json").find("\"name\": \"render-path\"") !=
              std::string::npos);
        const auto extra = play("reports-outcomes-extra", ExtraRefusal);
        CHECK(extra.first == 2 && extra.second == 9);
        const auto reason = play("reports-outcomes-reason", OtherReason);
        CHECK(reason.first == 2 && reason.second == 6);
        CHECK(read_text(work / "reports-outcomes-reason" / "replay-divergence.json").find("refusal 7") != std::string::npos);
        const auto nochoice = play("reports-outcomes-nochoice", SwitchWithoutChoice);
        CHECK(nochoice.first == 2 && nochoice.second == 11);
        CHECK(read_text(work / "reports-outcomes-nochoice" / "replay-divergence.json").find("without a choice") !=
              std::string::npos);
        GcnSessionOptions io{}; io.inputs_only = true;
        const auto counted = play("reports-outcomes-inputs", NoRefusal, io);
        CHECK(counted.first == GCN_SESSION_EXIT_DIVERGED && counted.second == 30);  // reported, playback continues
        CHECK(result_has(work / "reports-outcomes-inputs", "\"render_path_mismatches\": 1"));

        // A damaged D row is a corrupt recording.
        {
            const fs::path bad = work / "render-outcomes-bad";
            fs::create_directories(bad);
            std::string b = t;
            b.replace(b.find("\nD 25 ") + 1, 30, "D 25 000000000000005e 2 2 7 0 5");
            std::ofstream(bad / "session.replay", std::ios::binary) << b;
            fs::copy_file(rec / "session.replay.state", bad / "session.replay.state");
            const Replay r = replay(bad, work / "reports-outcomes-bad");
            CHECK(r.code == 2 && r.fields == 0);
            CHECK(result_has(work / "reports-outcomes-bad", "invalid renderer outcome record"));
        }
    }

    // 20. RPROFILE: the host render profile. Strict playback refuses another;
    // inputs-only playback warns. A renderer that refuses the session hook
    // stops the recording (truncated) or refuses the replay.
    {
        auto profile_lines = [](const char* profile) {
            static std::string value;
            value = profile;
            return std::vector<GcnSessionHeaderLine>{
                {"BUILD", "1.0 engine", GCN_SESSION_REQUIRED, "different build"},
                {"GPU", "Test GPU 1", GCN_SESSION_WARNING, "different GPU"},
                {"RPROFILE", value.c_str(), GCN_SESSION_REQUIRED, "different host render profile"}};
        };
        const char* recorded = "caps=1f msaa=4 scale=2 anisotropy=16 depth=41 ubershader=0 path=1 backend=4";
        const fs::path rec = work / "render-profile";
        {
            const auto lines = profile_lines(recorded);
            GcnSessionOptions o{};
            REQUIRE(gcn_session_record_begin(rec.string().c_str(), lines.data(), lines.size(), &media.media, &o));
            Machine m;
            for (int f = 0; f < 10; ++f) REQUIRE(step(m, false));
            gcn_session_render_failed("the renderer refused the session's renderer path hook");
            gcn_session_close(m.field, m.cycles);
        }
        CHECK(read_text(rec / "session.replay").find("\nX 9 renderer the renderer refused") != std::string::npos);
        for (const bool inputs : {false, true}) {
            const auto lines = profile_lines("caps=1e msaa=4 scale=2 anisotropy=16 depth=41 ubershader=0 path=1 backend=4");
            GcnSessionOptions o{}; o.inputs_only = inputs;
            const std::string reports = (work / (inputs ? "reports-rprofile-inputs" : "reports-rprofile")).string();
            fs::create_directories(reports); o.report_directory = reports.c_str();
            const bool begun = gcn_session_replay_begin(rec.string().c_str(), lines.data(), lines.size(), &o, nullptr);
            CHECK(begun == inputs);
            if (begun) { Machine r; while (step(r, true)) {} CHECK(r.field == 10); }
            gcn_session_close(0, 0);
            CHECK(gcn_session_exit_code(0) == (inputs ? 0 : 2));
        }
        CHECK(result_has(work / "reports-rprofile", "RPROFILE: different host render profile"));
        CHECK(result_has(work / "reports-rprofile-inputs", "\"truncated\": true"));
        CHECK(result_has(work / "reports-rprofile-inputs", "\"recording_stop\": \"renderer: "));
        // Same profile, the replay's renderer refuses the hook: refused.
        const auto lines = profile_lines(recorded);
        GcnSessionOptions o{}; const std::string reports = (work / "reports-hook-refused").string();
        fs::create_directories(reports); o.report_directory = reports.c_str();
        REQUIRE(gcn_session_replay_begin(rec.string().c_str(), lines.data(), lines.size(), &o, nullptr));
        gcn_session_render_failed("the renderer refused the session's renderer path hook");
        gcn_session_close(0, 0);
        CHECK(gcn_session_exit_code(0) == 2);
        CHECK(result_has(work / "reports-hook-refused", "\"outcome\": \"refused\""));
    }

    CHECK(file_hash(card_file) == card_before);
    if (failures) { std::fprintf(stderr, "%d session replay check(s) failed\n", failures); return 1; }
    std::puts("PASS session replay: round trip, on-change rows, title ticks, view/mouse, divergence report, "
              "identity reasons, truncated tail, overlong line, until/paced, full digest, cap, blocked writer, disc identity, "
              "renderer path (start set, switches, empty/warm cache, divergence, blocking switch), media volatility, "
              "inputs-only playback (other build, continued divergence, late events, damaged record), outcomes "
              "(refused, corrupt, diverged, incomplete, host failure), unavailable identities, "
              "architectural state digest, format 2 refusal, "
              "default report directory, shutdown race and typed early stops, decide/drawn outcomes, render profile");
    return 0;
}
