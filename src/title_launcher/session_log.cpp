// SPDX-License-Identifier: MIT
#include "session_log.hpp"

#include <SDL3/SDL.h>

#include <cerrno>
#include <chrono>
#include <cstdint>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <mutex>
#include <system_error>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <fcntl.h>
#include <io.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace {
int seek_to(std::FILE* file, long long offset) {
#ifdef _WIN32
    return _fseeki64(file, offset, SEEK_SET);
#else
    return fseeko(file, static_cast<off_t>(offset), SEEK_SET);
#endif
}
}  // namespace

namespace gcnllr::session_log {
namespace {

// One file across runs. Past the cap it keeps only its newest half, so the
// failure a player just hit -- and the runs just before it -- always survive.
constexpr std::uintmax_t file_cap = 8u * 1024u * 1024u;
constexpr std::uintmax_t file_keep = 4u * 1024u * 1024u;
constexpr const char* log_name = "launcher.log";

struct State {
    std::mutex mutex;
    std::condition_variable drained_cv;
    bool started = false;
    bool drained = false;
    fs::path path;
    std::string title;
    std::string version;
    std::FILE* file = nullptr;
    std::uintmax_t written = 0;
    bool at_line_start = true;
#ifdef _WIN32
    HANDLE read_end = nullptr;
    HANDLE write_end = nullptr;
    HANDLE tee = nullptr;
#else
    int read_end = -1;
    int tee = -1;
#endif
};

// Never destroyed: the detached reader may outlive static destruction.
State& state() {
    static State* s = new State;
    return *s;
}

std::FILE* open_append(const fs::path& path) {
#ifdef _WIN32
    return _wfopen(path.c_str(), L"ab");
#else
    return std::fopen(path.c_str(), "ab");
#endif
}

std::string local_time(const char* format, bool millis) {
    const auto now = std::chrono::system_clock::now();
    const std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char text[64];
    std::strftime(text, sizeof text, format, &tm);
    std::string out = text;
    if (millis) {
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            now.time_since_epoch()).count() % 1000;
        char suffix[8];
        std::snprintf(suffix, sizeof suffix, ".%03d", static_cast<int>(ms));
        out += suffix;
    }
    return out;
}

std::FILE* open_mode(const fs::path& path, bool write) {
#ifdef _WIN32
    return _wfopen(path.c_str(), write ? L"wb" : L"rb");
#else
    return std::fopen(path.c_str(), write ? "wb" : "rb");
#endif
}

// Keep the newest `keep` bytes of the file, starting at a line boundary.
void keep_tail(const fs::path& path, std::uintmax_t keep) {
    std::error_code ec;
    const std::uintmax_t size = fs::file_size(path, ec);
    if (ec || size <= keep) return;
    std::string tail;
    if (std::FILE* in = open_mode(path, false)) {
        tail.resize(static_cast<size_t>(keep));
        if (seek_to(in, static_cast<long long>(size - keep)) == 0)
            tail.resize(std::fread(tail.data(), 1, tail.size(), in));
        else
            tail.clear();
        std::fclose(in);
    }
    const size_t newline = tail.find('\n');
    tail.erase(0, newline == std::string::npos ? 0 : newline + 1);
    const fs::path temporary = path.parent_path() / (path.filename().native() + fs::path::string_type(1, '~'));
    if (std::FILE* out = open_mode(temporary, true)) {
        static const char note[] = "[earlier lines removed to keep this file small]\n";
        std::fwrite(note, 1, sizeof note - 1, out);
        std::fwrite(tail.data(), 1, tail.size(), out);
        std::fclose(out);
        fs::rename(temporary, path, ec);
        if (ec) fs::remove(temporary, ec);
    }
}

// Caller holds the mutex.
void trim_if_full() {
    State& s = state();
    if (!s.file || s.written < file_cap) return;
    std::fclose(s.file);
    keep_tail(s.path, file_keep);
    s.file = open_append(s.path);
    std::error_code ec;
    s.written = s.file ? fs::file_size(s.path, ec) : 0;
    if (ec) s.written = 0;
}

// Caller holds the mutex. Timestamps each line so two players' logs line up.
void append(const char* data, size_t size) {
    State& s = state();
    if (!s.file) return;
    size_t begin = 0;
    while (begin < size) {
        trim_if_full();
        if (!s.file) return;
        if (s.at_line_start) {
            const std::string stamp = "[" + local_time("%H:%M:%S", true) + "] ";
            std::fwrite(stamp.data(), 1, stamp.size(), s.file);
            s.written += stamp.size();
            s.at_line_start = false;
        }
        const void* newline = std::memchr(data + begin, '\n', size - begin);
        const size_t end = newline
            ? static_cast<size_t>(static_cast<const char*>(newline) - data) + 1
            : size;
        std::fwrite(data + begin, 1, end - begin, s.file);
        s.written += end - begin;
        if (newline) s.at_line_start = true;
        begin = end;
    }
    std::fflush(s.file);
}

void write_header() {
    State& s = state();
    const std::string header =
        "=== " + s.title + " " + s.version + " | session start " +
        local_time("%Y-%m-%d %H:%M:%S", false) + " | " + SDL_GetPlatform() + " ===\n";
    append(header.data(), header.size());
}

void reader_main() {
    State& s = state();
    char buffer[4096];
    for (;;) {
#ifdef _WIN32
        DWORD got = 0;
        if (!ReadFile(s.read_end, buffer, sizeof buffer, &got, nullptr) || got == 0) break;
        if (s.tee) {
            DWORD put = 0;
            (void)WriteFile(s.tee, buffer, got, &put, nullptr);
        }
#else
        const ssize_t got = read(s.read_end, buffer, sizeof buffer);
        if (got < 0 && errno == EINTR) continue;
        if (got <= 0) break;
        if (s.tee >= 0) (void)!write(s.tee, buffer, static_cast<size_t>(got));
#endif
        std::lock_guard<std::mutex> lock(s.mutex);
        append(buffer, static_cast<size_t>(got));
    }
    std::lock_guard<std::mutex> lock(s.mutex);
    s.drained = true;
    s.drained_cv.notify_all();
}

// SDL's own log goes to the debugger on Windows; send it where we capture.
void SDLCALL sdl_log(void*, int category, SDL_LogPriority priority, const char* message) {
    std::fprintf(stderr, "SDL[%d/%d]: %s\n", category, static_cast<int>(priority),
                 message ? message : "");
}

#ifdef _WIN32
bool redirect_stdio() {
    State& s = state();
    SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
    if (!CreatePipe(&s.read_end, &s.write_end, &inherit, 64 * 1024)) return false;
    SetHandleInformation(s.read_end, HANDLE_FLAG_INHERIT, 0);
    // Keep whatever stderr already reached (a console or a redirect).
    HANDLE previous = GetStdHandle(STD_ERROR_HANDLE);
    if (previous && previous != INVALID_HANDLE_VALUE &&
        GetFileType(previous) != FILE_TYPE_UNKNOWN)
        DuplicateHandle(GetCurrentProcess(), previous, GetCurrentProcess(), &s.tee, 0,
                        FALSE, DUPLICATE_SAME_ACCESS);
    // A GUI process may start with no CRT stdout/stderr; give them a stream
    // first so _dup2 has a descriptor to replace.
    for (std::FILE* stream : {stdout, stderr}) {
        if (_fileno(stream) < 0) {
            std::FILE* ignored = nullptr;
            (void)freopen_s(&ignored, "NUL", "w", stream);
        }
    }
    const int fd = _open_osfhandle(reinterpret_cast<intptr_t>(s.write_end), _O_WRONLY | _O_BINARY);
    if (fd < 0) return false;
    bool ok = _dup2(fd, _fileno(stdout)) == 0 && _dup2(fd, _fileno(stderr)) == 0;
    // fd owns write_end now; the duplicates on 1 and 2 keep the pipe open.
    _close(fd);
    s.write_end = nullptr;
    // Child processes (the game) inherit the standard handles: point them at
    // the duplicates, inheritable, since a GUI CRT does not do this itself.
    const struct { std::FILE* stream; DWORD id; } targets[] = {
        {stdout, STD_OUTPUT_HANDLE}, {stderr, STD_ERROR_HANDLE}};
    for (const auto& target : targets) {
        const HANDLE h = reinterpret_cast<HANDLE>(_get_osfhandle(_fileno(target.stream)));
        if (h == INVALID_HANDLE_VALUE ||
            !SetHandleInformation(h, HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT) ||
            !SetStdHandle(target.id, h))
            ok = false;
    }
    setvbuf(stdout, nullptr, _IONBF, 0);
    setvbuf(stderr, nullptr, _IONBF, 0);
    return ok;
}

void restore_stdio() {
    std::fflush(stdout);
    std::fflush(stderr);
    // Closing every write end we own lets the reader see end-of-file once the
    // game process (which holds an inherited copy) has exited.
    const int null_fd = _open("NUL", _O_WRONLY);
    if (null_fd >= 0) {
        _dup2(null_fd, _fileno(stdout));
        _dup2(null_fd, _fileno(stderr));
        _close(null_fd);
    }
    SetStdHandle(STD_OUTPUT_HANDLE, nullptr);
    SetStdHandle(STD_ERROR_HANDLE, nullptr);
}
#else
bool redirect_stdio() {
    State& s = state();
    int pipe_fds[2];
    if (pipe(pipe_fds) != 0) return false;
    fcntl(pipe_fds[0], F_SETFD, FD_CLOEXEC);
    s.read_end = pipe_fds[0];
    if (fcntl(STDERR_FILENO, F_GETFD) != -1) s.tee = dup(STDERR_FILENO);
    if (s.tee >= 0) fcntl(s.tee, F_SETFD, FD_CLOEXEC);
    const bool ok = dup2(pipe_fds[1], STDOUT_FILENO) >= 0 && dup2(pipe_fds[1], STDERR_FILENO) >= 0;
    close(pipe_fds[1]);
    setvbuf(stdout, nullptr, _IONBF, 0);
    setvbuf(stderr, nullptr, _IONBF, 0);
    return ok;
}

void restore_stdio() {
    std::fflush(stdout);
    std::fflush(stderr);
    const int null_fd = open("/dev/null", O_WRONLY);
    if (null_fd >= 0) {
        dup2(null_fd, STDOUT_FILENO);
        dup2(null_fd, STDERR_FILENO);
        close(null_fd);
    }
}
#endif

}  // namespace

void start(const fs::path& profile_directory, const char* title, const char* version) {
    State& s = state();
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        if (s.started) return;
        s.started = true;
        const fs::path directory = profile_directory / "logs";
        s.path = directory / log_name;
        s.title = title ? title : "";
        s.version = version ? version : "";
        std::error_code ec;
        fs::create_directories(directory, ec);
        keep_tail(s.path, file_keep);
        s.file = open_append(s.path);
        if (!s.file) return;
        s.written = fs::file_size(s.path, ec);
        if (ec) s.written = 0;
        write_header();
    }
    if (!redirect_stdio()) {
        std::lock_guard<std::mutex> lock(s.mutex);
        static const char failed[] = "session log: could not capture stdout/stderr\n";
        append(failed, sizeof failed - 1);
        return;
    }
    std::thread(reader_main).detach();
    SDL_SetLogOutputFunction(sdl_log, nullptr);
}

void stop() {
    State& s = state();
    {
        std::lock_guard<std::mutex> lock(s.mutex);
        if (!s.started || !s.file) return;
    }
    SDL_SetLogOutputFunction(SDL_GetDefaultLogOutputFunction(), nullptr);
    restore_stdio();
    std::unique_lock<std::mutex> lock(s.mutex);
    // A game process still holding the pipe keeps it open; do not hang exit.
    s.drained_cv.wait_for(lock, std::chrono::seconds(2), [&] { return s.drained; });
    if (s.file) std::fflush(s.file);
}

}  // namespace gcnllr::session_log
