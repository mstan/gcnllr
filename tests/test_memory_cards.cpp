// SPDX-License-Identifier: MIT
// A configured memory card whose file is missing is created blank, in a folder that
// may not exist yet; an existing card is never touched.
#include "../src/title_launcher/gamecube_memory_cards.hpp"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace fs = std::filesystem;

static int failures = 0;
static void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what);
        ++failures;
    }
}

static std::vector<char> bytes(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

int main() {
    const auto stamp = std::to_string(std::chrono::steady_clock::now().time_since_epoch().count());
    const auto root = fs::temp_directory_path() / ("gcnllr-cards-" + stamp);
    const auto card = root / "missing" / "MemoryCardB.raw";

    gcnllr::cards::ensure(card, 1);
    check(fs::exists(card), "missing card is created");
    check(fs::file_size(card) == 256u * 0x2000u, "created card is a standard 251-block card");
    const auto usage = gcnllr::cards::inspect(card);
    check(usage.formatted && usage.used == 0, "created card is formatted and empty");

    const auto before = bytes(card);
    gcnllr::cards::ensure(card, 1);
    check(bytes(card) == before, "existing card is left unchanged");

    std::error_code error;
    fs::remove_all(root, error);
    if (failures)
        return 1;
    std::puts("memory card creation contract ok");
    return 0;
}
