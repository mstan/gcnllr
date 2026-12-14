// SPDX-License-Identifier: MIT
// Always-on, bounded launcher log: <profile>/logs/launcher.log.
#pragma once

#include <filesystem>

namespace gcnllr::session_log {

// Route this process's stdout/stderr -- and, by inheritance, the game
// process's -- into ONE file, <profile>/logs/launcher.log, timestamped per
// line, every run appended after a session header. The file is capped: when
// it passes its limit only its newest part is kept. Output that had somewhere
// to go before (a console, a redirect) still goes there too.
// Safe to call once; later calls do nothing. Never throws.
void start(const std::filesystem::path& profile_directory, const char* title,
           const char* version);

// Flush and drain what the pipe still holds, then stop capturing. Called
// before the launcher exits so its last lines reach the file.
void stop();

}  // namespace gcnllr::session_log
