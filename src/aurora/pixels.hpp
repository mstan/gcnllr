// SPDX-License-Identifier: MIT
#pragma once
#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace gcnllr {
// Publish the real VI YUY2 field as the tiled RGBA8 format Aurora accepts.
// Integer BT.601 studio-range conversion; padding is opaque black.
inline std::vector<std::uint8_t> tile_xfb(const std::uint8_t* src,
                                        std::uint32_t width, std::uint32_t height,
                                        std::uint32_t stride) {
    if (!src || !width || !height || width > 2048 || height > 2048 ||
        (width & 1) || stride < width * 2 || stride > 16384)
        throw std::invalid_argument("Invalid VI field geometry");
    const auto padded_w = (width + 3u) & ~3u;
    const auto padded_h = (height + 3u) & ~3u;
    std::vector<std::uint8_t> out(static_cast<std::size_t>(padded_w) * padded_h * 4, 0);
    auto clamp = [](int n) { return static_cast<std::uint8_t>(std::clamp(n, 0, 255)); };
    for (std::uint32_t y = 0; y < padded_h; ++y) {
        for (std::uint32_t x = 0; x < padded_w; ++x) {
            const auto block = (static_cast<std::size_t>(y / 4) * (padded_w / 4) + x / 4) * 64;
            const auto pixel = ((y & 3) * 4 + (x & 3)) * 2;
            out[block + pixel] = 255;
            if (x >= width || y >= height) continue;
            const auto* pair = src + static_cast<std::size_t>(y) * stride + (x & ~1u) * 2;
            const int c = int(pair[(x & 1u) ? 2 : 0]) - 16;
            const int d = int(pair[1]) - 128, e = int(pair[3]) - 128;
            out[block + pixel + 1] = clamp((298 * c + 409 * e + 128) >> 8);
            out[block + 32 + pixel] = clamp((298 * c - 100 * d - 208 * e + 128) >> 8);
            out[block + 32 + pixel + 1] = clamp((298 * c + 516 * d + 128) >> 8);
        }
    }
    return out;
}
}
