// SPDX-License-Identifier: MIT
#include "../src/aurora/pixels.hpp"
#include <array>
#include <cstdio>
#include <stdexcept>

int main() {
    const std::array<std::uint8_t, 8> input{16,128,235,128,81,90,81,240};
    auto output = gcnllr::tile_xfb(input.data(), 4, 1, 8);
    // Black, white, and saturated red are independent BT.601 reference values.
    if (output.size() != 64 || output[0] != 255 || output[1] != 0 || output[32] != 0 || output[33] != 0 ||
        output[3] != 255 || output[34] != 255 || output[35] != 255 ||
        output[5] < 250 || output[36] > 2 || output[37] > 2) {
        std::fprintf(stderr, "VI field pixels differ from known BT.601 values\n");
        return 1;
    }
    // Odd dimensions, short rows and oversized fields must not read caller RAM.
    for (const auto width : {0u, 3u, 4096u}) {
        try { gcnllr::tile_xfb(input.data(), width, 1, 8); return 1; }
        catch (const std::invalid_argument&) {}
    }
    try { gcnllr::tile_xfb(input.data(), 4, 1, 7); return 1; }
    catch (const std::invalid_argument&) {}
    return 0;
}
