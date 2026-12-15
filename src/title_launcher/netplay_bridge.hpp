// SPDX-License-Identifier: MIT
// Online matches: the launcher keeps the lobby's ICE links and relays the
// match between them and the child game process over a private pipe pair.
#pragma once

#include "recomp_launcher.h"

#include <memory>
#include <string>

namespace gcnllr::netplay_bridge {

class Bridge;
struct BridgeDeleter {
    void operator()(Bridge*) const;
};
using BridgePtr = std::unique_ptr<Bridge, BridgeDeleter>;

// Take this launch's completed waiting-room ICE agents (host: one per guest
// seat; guest: the one to the host) and create the pipe pair. child_input and
// child_output are the inheritable handle values the game process receives
// (--netplay-pipe). Throws std::runtime_error with a player-facing reason.
BridgePtr open(const RecompLauncherCNetplayLaunch& match, std::string& child_input,
               std::string& child_output);

// After the game process exists: drop this process's copies of the child's
// pipe ends and start relaying.
void start(Bridge& bridge);

// Stop relaying, log a one-line summary, release the agents and the pipe.
void close(BridgePtr& bridge);

}  // namespace gcnllr::netplay_bridge
