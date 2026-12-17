// SPDX-License-Identifier: MIT
// Read-only GameCube disc image access for Play and replay.
//
// Every container (GCM/ISO, GameCube CISO, GCZ, WIA, RVZ, NKit) is decoded by
// the pinned recomp-image-core Nintendo profile. This tool only applies the
// title's admission policy to the logical disc and writes a plain image.
//
//   gcnllr-disc-image describe <image>
//   gcnllr-disc-image expand <image> <disc-size> <output> [<verification-cache>]
//
// Both print one JSON object on success and a reason on stderr on failure.
// describe reads only the disc header. expand reads the logical disc once,
// sequentially; for an NKit image that pass is the core's restore check
// (skipped only for a file the launcher already verified and stamped), so a
// restore that does not match the original disc is never written out.
#include <recomp_image/nintendo_disc.hpp>

#include <algorithm>
#include <cerrno>
#include <cinttypes>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#endif

namespace {

namespace fs = std::filesystem;
using recomp_image::NintendoDisc;

// Converters may stop at the last stored block or round up past the disc end.
constexpr uint64_t kTrailingAllowance = 32ull << 20;
constexpr uint64_t kChunk = 4ull << 20;

// Paths keep their exact spelling: UTF-16 command line on Windows, bytes elsewhere.
struct Arguments {
    Arguments(int argc, char** argv) {
#ifdef _WIN32
        int count = 0;
        LPWSTR* wide = CommandLineToArgvW(GetCommandLineW(), &count);
        if (!wide) throw std::runtime_error("Cannot read the command line.");
        for (int i = 0; i < count; ++i) paths.emplace_back(wide[i]);
        LocalFree(wide);
        (void)argc;
        (void)argv;
#else
        for (int i = 0; i < argc; ++i) paths.emplace_back(argv[i]);
#endif
    }
    std::vector<fs::path> paths;
};

std::string json_text(const std::string& value) {
    std::string out;
    for (const unsigned char c : value) {
        if (c == '"' || c == '\\') {
            out += '\\';
            out += static_cast<char>(c);
        } else if (c >= 0x20 && c < 0x7f) {
            out += static_cast<char>(c);
        } else {
            char escaped[8];
            std::snprintf(escaped, sizeof(escaped), "\\u%04x", c);
            out += escaped;
        }
    }
    return out;
}

void print_summary(NintendoDisc& disc) {
    std::printf("{\"container\":\"%s\",\"nkit\":%s,\"size\":%" PRIu64 ",\"source_size\":%" PRIu64
                ",\"game_id\":\"%s\",\"disc_number\":%u,\"disc_version\":%u}\n",
                disc.container_name(), disc.nkit() ? "true" : "false", disc.size(), disc.source_size(),
                json_text(disc.game_id()).c_str(), disc.disc_number(), disc.disc_version());
}

uint64_t parse_size(const char* text) {
    char* end = nullptr;
    errno = 0;
    const unsigned long long value = std::strtoull(text, &end, 10);
    if (errno || !end || *end || !value) throw std::runtime_error("Invalid GameCube disc size.");
    return value;
}

struct Output {
    explicit Output(const fs::path& path) {
#ifdef _WIN32
        file = _wfopen(path.c_str(), L"wb");
#else
        file = std::fopen(path.c_str(), "wb");
#endif
        if (!file) throw std::runtime_error("Cannot create the disc cache file.");
    }
    ~Output() {
        if (file) std::fclose(file);
    }
    void write(const unsigned char* data, size_t size) {
        if (std::fwrite(data, 1, size, file) != size) throw std::runtime_error("Cannot write the disc cache file.");
    }
    void close() {
        FILE* closing = file;
        file = nullptr;
        if (std::fclose(closing)) throw std::runtime_error("Cannot write the disc cache file.");
    }
    FILE* file = nullptr;
};

void expand(NintendoDisc& disc, uint64_t total, const fs::path& path) {
    const uint64_t logical = disc.size();
    if (logical > total + kTrailingAllowance) throw std::runtime_error("This image is too large for a GameCube disc.");
    std::vector<unsigned char> buffer(kChunk);
    Output output(path);
    for (uint64_t at = 0; at < logical;) {
        const size_t take = static_cast<size_t>(std::min<uint64_t>(kChunk, logical - at));
        disc.read_into(at, buffer.data(), take);
        if (at < total) output.write(buffer.data(), static_cast<size_t>(std::min<uint64_t>(take, total - at)));
        if (at + take > total) {
            const size_t skip = at < total ? static_cast<size_t>(total - at) : 0;
            if (std::any_of(buffer.begin() + skip, buffer.begin() + take, [](unsigned char b) { return b != 0; }))
                throw std::runtime_error("Unexpected data beyond the GameCube disc.");
        }
        at += take;
    }
    if (!disc.restore_verified())
        throw std::runtime_error("The NKit image was not verified against its original disc.");
    // A short raw image is padded to the full disc; admission verifies content.
    std::fill(buffer.begin(), buffer.end(), 0);
    for (uint64_t at = logical; at < total;) {
        const size_t take = static_cast<size_t>(std::min<uint64_t>(kChunk, total - at));
        output.write(buffer.data(), take);
        at += take;
    }
    output.close();
}

int usage() {
    std::fprintf(stderr, "usage: gcnllr-disc-image describe <image> | "
                         "expand <image> <disc-size> <output> [<verification-cache>]\n");
    return 2;
}

}  // namespace

int main(int argc, char** argv) {
    try {
        const Arguments arguments(argc, argv);
        const auto& path = arguments.paths;
        argc = static_cast<int>(path.size());
        if (argc < 3) return usage();
        const std::string command = path[1].string();
        if (command == "describe" && argc == 3) {
            NintendoDisc disc(path[2]);
            print_summary(disc);
            return 0;
        }
        if (command == "expand" && (argc == 5 || argc == 6)) {
            const uint64_t total = parse_size(path[3].string().c_str());
            NintendoDisc::Options options;
            if (argc == 6) options.verification_cache = path[5];
            NintendoDisc disc(path[2], options);
            expand(disc, total, path[4]);
            print_summary(disc);
            return 0;
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    return usage();
}
