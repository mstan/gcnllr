// SPDX-License-Identifier: MIT
#pragma once
#include <gc_wii/disc_source.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Each caller owns an independent reader. No shared seek or decoder state. */
bool gcn_gamecube_open(const char* path, GcnDiscSource* output);
#ifdef __cplusplus
}
#include <filesystem>
GcnDiscSource gcn_open_title_disc(const std::filesystem::path& path,
                                  const std::filesystem::path& stamps, uint64_t extent);
#endif
