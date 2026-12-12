// SPDX-License-Identifier: MIT
// Gameplay Diagnostics session contract over a stub machine; no game data.
// Ported from snesrecomp runner/tests/diagnostics (record/playback,
// divergence, identity rejection, interrupted final input, CRLF tolerance)
// and extended for the GameCube session: rows only on change, title-tick
// admissions, recorded view and mouse values, card/SRAM media volatility,
// the per-session byte cap and a blocked writer.
#include "session_replay.h"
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
static bool step(Machine& m, bool scrambled, uint64_t diverge_at = 0) {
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
    if (m.field % 3 == 1) {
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
static Replay replay(const fs::path& dir, const fs::path& reports, const char* build = "1.0 engine",
                     const char* gpu = "Test GPU 1", GcnSessionOptions options = {}, uint64_t diverge_at = 0) {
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
    while (step(m, true, diverge_at)) {}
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
    CHECK(text.rfind("GCNREPLAY 1\nBUILD 1.0 engine\nROM GALE01 2 1459978240\n", 0) == 0);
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
    CHECK(read_text(work / "reports-ok" / "replay-result.json").find("\"outcome\": \"complete\"") != std::string::npos);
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

    // 4. Identity: a different build is refused with its reason; a different
    // GPU is a warning only.
    const Replay other = replay(base, work / "reports-build", "0.9 engine");
    CHECK(other.code == 2 && other.failed && other.fields == 0);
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
        CHECK(t.find("\nX ") != std::string::npos && t.find("cap") != std::string::npos);
        const Replay r = replay(capped, work / "reports-capped");
        CHECK(r.code == 0 && r.finished && r.fields > 50 && r.fields < 600);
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
    }

    // 10. Disc identity sidecar.
    {
        const fs::path disc = work / "disc.iso";
        { std::ofstream out(disc, std::ios::binary); for (int i = 0; i < 300000; ++i) out.put(char(i)); }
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
        // SHA-256 of bytes i % 256 for i < 300000 (Python hashlib).
        CHECK(read_text(rec / "disc.sha256") ==
              "5576a58a474142a55f619be58eea2c14d7d7937cb99d5ef600a704fcde5ddbd8\n");
        const auto lines2 = header();
        GcnSessionOptions p{}; const std::string reports = (work / "reports-disc").string(); p.report_directory = reports.c_str();
        fs::create_directories(work / "reports-disc");
        GcnSessionMedia out{};
        REQUIRE(gcn_session_replay_begin(rec.string().c_str(), lines2.data(), lines2.size(), &p, &out));
        CHECK(gcn_session_verify_disc(disc.string().c_str()));
        gcn_session_close(0, 0);
        const fs::path other_disc = work / "other.iso";
        { std::ofstream out2(other_disc, std::ios::binary); out2 << "not the disc"; }
        REQUIRE(gcn_session_replay_begin(rec.string().c_str(), lines2.data(), lines2.size(), &p, &out));
        CHECK(!gcn_session_verify_disc(other_disc.string().c_str()));
        CHECK(gcn_session_exit_code(0) == 2);
        gcn_session_close(0, 0);
    }

    // 11. Renderer cache start state: captured before the renderer opens it,
    // mounted unchanged in a new directory; the player's cache is untouched.
    {
        const fs::path cache = work / "display-cache";
        fs::create_directories(cache / "manifests");
        fs::create_directories(cache / "recipes v1");
        { std::ofstream o(cache / "manifests" / "seed.db", std::ios::binary); for (int i = 0; i < 70000; ++i) o.put(char(i * 7)); }
        { std::ofstream o(cache / "recipes v1" / "pipeline_cache.db", std::ios::binary); o << "recipes"; }
        { std::ofstream o(cache / "dawn_cache.db", std::ios::binary); o << std::string(4096, 'd'); }
        const fs::path outside = work / "package-seed.db";
        { std::ofstream o(outside, std::ios::binary); o << "packaged seed"; }
        const uint64_t seed_before = file_hash(cache / "manifests" / "seed.db");
        const fs::path rec = work / "render-record";
        const auto lines = header();
        GcnSessionOptions o{};
        gcn_session_capture_render_cache(cache.string().c_str(), (cache / "manifests" / "seed.db").string().c_str());
        REQUIRE(gcn_session_record_begin(rec.string().c_str(), lines.data(), lines.size(), &media.media, &o));
        Machine m;
        for (int f = 0; f < 20; ++f) REQUIRE(step(m, false));
        gcn_session_close(m.field, m.cycles);
        const std::string text = read_text(rec / "session.replay");
        CHECK(text.find("\nRCACHE files 3 seed manifests/seed.db\n") != std::string::npos);
        CHECK(text.find(" recipes v1/pipeline_cache.db\n") != std::string::npos);
        CHECK(count_rows(text, 'S') == 4);  // card A + three cache files
        const fs::path reports = work / "reports-render";
        fs::create_directories(reports);
        GcnSessionOptions p{}; const std::string report_dir = reports.string(); p.report_directory = report_dir.c_str();
        GcnSessionMedia out{};
        REQUIRE(gcn_session_replay_begin(rec.string().c_str(), lines.data(), lines.size(), &p, &out));
        char dir[1024], seed[1024];
        CHECK(gcn_session_render_cache(dir, sizeof dir, seed, sizeof seed) == 1);
        const fs::path mounted = fs::path(dir);
        CHECK(fs::equivalent(mounted, reports / "render-cache"));
        CHECK(file_hash(mounted / "manifests" / "seed.db") == seed_before);
        CHECK(read_text(mounted / "recipes v1" / "pipeline_cache.db") == "recipes");
        CHECK(fs::file_size(mounted / "dawn_cache.db") == 4096);
        CHECK(fs::equivalent(fs::path(seed), mounted / "manifests" / "seed.db"));
        Machine r;
        if (out.card[0].data) r.card.assign(out.card[0].data, out.card[0].data + out.card[0].size);
        while (step(r, true)) {}
        CHECK(gcn_session_finished() && !gcn_session_failed());
        gcn_session_close(r.field, r.cycles);
        CHECK(file_hash(cache / "manifests" / "seed.db") == seed_before);

        // A seed outside the cache (a packaged seed) travels as its own file;
        // a second mount in the same report directory gets a new directory.
        const fs::path rec2 = work / "render-record-package";
        gcn_session_capture_render_cache(cache.string().c_str(), outside.string().c_str());
        REQUIRE(gcn_session_record_begin(rec2.string().c_str(), lines.data(), lines.size(), &media.media, &o));
        gcn_session_close(0, 0);
        CHECK(read_text(rec2 / "session.replay").find("\nRCACHE files 4 seed seed/package-seed.db\n") != std::string::npos);
        REQUIRE(gcn_session_replay_begin(rec2.string().c_str(), lines.data(), lines.size(), &p, &out));
        CHECK(gcn_session_render_cache(dir, sizeof dir, seed, sizeof seed) == 1);
        CHECK(fs::equivalent(fs::path(dir), reports / "render-cache-2"));
        CHECK(read_text(seed) == "packaged seed");
        gcn_session_close(0, 0);

        // Without a capture the header says so and playback mounts nothing.
        const fs::path rec3 = work / "render-record-none";
        REQUIRE(gcn_session_record_begin(rec3.string().c_str(), lines.data(), lines.size(), &media.media, &o));
        gcn_session_close(0, 0);
        CHECK(read_text(rec3 / "session.replay").find("\nRCACHE none not-captured\n") != std::string::npos);
        REQUIRE(gcn_session_replay_begin(rec3.string().c_str(), lines.data(), lines.size(), &p, &out));
        CHECK(gcn_session_render_cache(dir, sizeof dir, seed, sizeof seed) == 0);
        gcn_session_close(0, 0);
    }

    CHECK(file_hash(card_file) == card_before);
    if (failures) { std::fprintf(stderr, "%d session replay check(s) failed\n", failures); return 1; }
    std::puts("PASS session replay: round trip, on-change rows, title ticks, view/mouse, divergence report, "
              "identity reasons, truncated tail, until/paced, full digest, cap, blocked writer, disc identity, "
              "renderer cache media, media volatility");
    return 0;
}
