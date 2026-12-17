// SPDX-License-Identifier: MIT
// Read-only GameCube disc image access for Play and replay.
//
// The drive, replay and admission use the same logical source.
#include "digest.hpp"
#include <iostream>
#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif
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

struct Mounted {
    GcnDiscSource source;
    ~Mounted() { gcn_disc_close(&source); }
};

int usage() {
    std::fprintf(stderr, "usage: gcnllr-disc-image describe <image> | "
                         "digest <image> <size> <stamps> | read <image> <size> <stamps> <offset> <length>\n");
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
        if ((command == "digest" && argc == 5) || (command == "read" && argc == 7)) {
            const uint64_t total = parse_size(path[3].string().c_str());
            Mounted disc{gcn_open_title_disc(path[2], path[4], total)};
            if (command == "read") {
                const uint64_t offset = path[5] == "0" ? 0 : parse_size(path[5].string().c_str());
                const uint64_t length = parse_size(path[6].string().c_str());
                if (offset > total || length > total-offset) throw std::runtime_error("Invalid disc range.");
#ifdef _WIN32
                _setmode(_fileno(stdout), _O_BINARY);
#endif
                std::vector<unsigned char> buffer(1u << 20);
                for (uint64_t done = 0; done < length;) {
                    const size_t n = size_t(std::min<uint64_t>(buffer.size(), length-done));
                    if (!gcn_disc_read(&disc.source, offset+done, buffer.data(), n) ||
                        std::fwrite(buffer.data(), 1, n, stdout) != n) throw std::runtime_error("Disc read failed.");
                    done += n;
                }
                return 0;
            }
            gcn_disc::Ranges ranges;
            uint64_t start, end;
            while (std::cin >> start) {
                if (!(std::cin >> end) || start >= end || end > total ||
                    (!ranges.empty() && start < ranges.back().second))
                    throw std::runtime_error("Invalid content ranges.");
                ranges.emplace_back(start, end);
            }
            if (!std::cin.eof()) throw std::runtime_error("Invalid content ranges.");
            std::string sha, content;
            if (!gcn_disc::digest(disc.source, nullptr, sha, ranges, &content))
                throw std::runtime_error("Cannot hash the disc.");
            std::printf("{\"sha256\":\"%s\",\"content\":\"%s\"}\n", sha.c_str(), content.c_str());
            return 0;
        }
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
    return usage();
}
