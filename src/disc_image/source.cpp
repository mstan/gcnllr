// SPDX-License-Identifier: MIT
#include "source.h"
#include <recomp_image/nintendo_disc.hpp>
#include <algorithm>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <stdexcept>

namespace {
using recomp_image::NintendoDisc;
namespace fs = std::filesystem;

fs::path host_path(const char* path) {
#ifdef _WIN32
    try { return fs::u8path(path); }
    catch (const fs::filesystem_error&) { return fs::path(path); }
#else
    return fs::path(path);
#endif
}

bool read_disc(void* context, uint64_t offset, void* output, size_t length) {
    auto& disc = *static_cast<NintendoDisc*>(context);
    try {
        const auto bytes = offset < disc.size() ? std::min<uint64_t>(length, disc.size()-offset) : 0;
        if (bytes) disc.read_into(offset, output, bytes);
        if (bytes < length) std::memset(static_cast<unsigned char*>(output)+bytes, 0, length-bytes);
        return true;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "GameCube disc read failed: %s\n", error.what());
        return false;
    }
}
}

GcnDiscSource gcn_open_title_disc(const fs::path& path, const fs::path& stamps, uint64_t size) {
    NintendoDisc::Options options;
    options.verification_cache = stamps;
    auto disc = std::make_unique<NintendoDisc>(path, options);
    disc->verify_restore();
    if (!size) size = disc->size();
    if (size > NintendoDisc::kGameCubeDiscSize || disc->size() > size + (32u << 20))
        throw std::runtime_error("Invalid GameCube disc extent");
    // Converters can round up the last block. Never discard nonzero data.
    for (uint64_t at = size; at < disc->size();) {
        unsigned char tail[32768];
        const size_t n = size_t(std::min<uint64_t>(disc->size()-at, sizeof tail));
        disc->read_into(at, tail, n);
        if (std::any_of(tail, tail+n, [](unsigned char b) { return b != 0; }))
            throw std::runtime_error("Unexpected data beyond the GameCube disc.");
        at += n;
    }
    return {disc.release(), size, read_disc,
            [](void* object) { delete static_cast<NintendoDisc*>(object); }};
}

extern "C" bool gcn_gamecube_open(const char* path, GcnDiscSource* output) {
    if (!path || !*path || !output) return false;
    try {
        const char* stamps = std::getenv("GCNLLR_DISC_VERIFICATION");
        const char* extent = std::getenv("GCNLLR_DISC_EXTENT");
        uint64_t size = 0;
        if (extent && *extent) {
            char* end = nullptr;
            size = std::strtoull(extent, &end, 10);
            if (*end || !size) throw std::runtime_error("Invalid GameCube disc extent");
        }
        *output = gcn_open_title_disc(host_path(path), stamps ? host_path(stamps) : fs::path{}, size);
        return true;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "Cannot open GameCube disc: %s\n", error.what());
        return false;
    }
}
