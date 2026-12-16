// SPDX-License-Identifier: MIT
#include "netplay_bridge.hpp"
#include "../recompcore/netplay_pipe_log.h"

#include "recomp_net/config.h"
#include "recomp_net/host_ice.h"
#include "recomp_net/lobby_client.h"
#include "recomp_net/packet_pipe.h"

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <stdexcept>
#include <thread>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <timeapi.h>
#endif

namespace gcnllr::netplay_bridge {

#ifdef _WIN32
namespace {

// The waiting room's latency probe (rnet_host_ice.c HI_RTT_MAGIC). A peer that
// has not yet handed its agent over may still send one; it is never match data.
constexpr char rtt_magic[] = "RNETHP1";
constexpr size_t rtt_magic_len = sizeof rtt_magic - 1;

struct Link {
    RNetIceAgent* agent = nullptr;
    int lobby_slot = -1;
    int session_slot = -1;
    bool alive = true;
    char path[8] = {};
    unsigned long long received = 0, sent = 0, rejected = 0;
};

}  // namespace

class Bridge {
public:
    bool host = false;
    rnet_u32 session_id = 0;
    int slot_count = 0;
    rnet_u32 magic = 0;
    std::array<Link, RNET_HOST_ICE_MAX_PEERS> links{};
    int link_count = 0;
    RNetPacketPipe* pipe = nullptr;
    HANDLE child_input = nullptr, child_output = nullptr;
    std::thread worker;
    std::atomic<bool> stopping{false};
    bool timer_raised = false;
    unsigned long long from_game = 0, to_game = 0;
    const char* end_reason = "stopped";

    unsigned reported_peak = 0;
    void pipe_failed() {
        log_match_pipe_history(pipe,"netplay bridge:");
        const unsigned code = rnet_packet_pipe_os_error(pipe);
        const auto stats = rnet_packet_pipe_stats(pipe);
        std::fprintf(stderr, "netplay bridge: session %u pipe %s error=%d at=%llu ms peak in=%u out=%u os_error=%u (%s)\n",
                     static_cast<unsigned>(session_id), stats.writing ? "write" : "read",
                     stats.error, static_cast<unsigned long long>(stats.failure_ms), stats.peak_in, stats.peak_out, code, rnet_packet_pipe_os_reason(code));
        end_reason = stats.error == RNET_PIPE_OVERFLOW ? "queue overflow" :
                     stats.error == RNET_PIPE_FRAME ? "malformed frame" :
                     stats.error == RNET_PIPE_MEMORY ? "queue allocation failed" : "pipe closed or I/O failure";
        stopping = true;
    }

    ~Bridge() {
        stopping = true;
        if (worker.joinable()) worker.join();
        if (timer_raised) timeEndPeriod(1);
        for (int i = 0; i < link_count; ++i)
            if (links[i].agent) rnet_host_ice_destroy_agent(links[i].agent);
        if (pipe) rnet_packet_pipe_close(pipe);
        if (child_input) CloseHandle(child_input);
        if (child_output) CloseHandle(child_output);
        rnet_lobby_set_match_active(0);
    }

    void send_to_peers(const rnet_u8* bytes, size_t size, int except) {
        for (int i = 0; i < link_count; ++i) {
            Link& link = links[i];
            if (i == except || !link.alive) continue;
            if (rnet_host_ice_agent_send(link.agent, bytes, size) == static_cast<int>(size)) ++link.sent;
        }
    }

    void link_failed(Link& link) {
        if (!link.alive) return;
        link.alive = false;
        // A guest only has an ICE link to the host. Relay the failed seat
        // before our own game can exit and send the host's BYE.
        if (host && slot_count > 2) {
            rnet_u8 bytes[RNET_PACKET_PIPE_MAX];
            const int n = rnet_packet_hub_departure(bytes, sizeof bytes, magic, session_id,
                                                     link.session_slot, slot_count);
            if (n > 0)
                for (int i = 0; i < 3; ++i) send_to_peers(bytes, static_cast<size_t>(n), -1);
        }
        if (link.session_slot >= 0 &&
            rnet_packet_pipe_link_lost(pipe, static_cast<rnet_u8>(link.session_slot)) < 0)
            pipe_failed();
        std::fprintf(stderr, "netplay bridge: the ICE link to %s (lobby seat %d) failed\n",
                     host ? "a guest" : "the host", link.lobby_slot + 1);
    }

    // One pass over every source. Returns true when anything moved.
    bool pass() {
        rnet_u8 bytes[RNET_PACKET_PIPE_MAX];
        bool moved = false;
        // Game -> network. Host: to every guest (the hub's fan-out). Guest: to the host.
        for (;;) {
            const int n = rnet_packet_pipe_recv(pipe, bytes, sizeof bytes);
            if (n == 0) break;
            if (n < 0) {
                pipe_failed();
                return moved;
            }
            ++from_game;
            moved = true;
            send_to_peers(bytes, static_cast<size_t>(n), -1);
        }
        // Network -> game.
        for (int i = 0; i < link_count; ++i) {
            Link& link = links[i];
            if (!link.alive) continue;
            if (rnet_host_ice_agent_pump(link.agent) != 0) {
                link_failed(link);
                continue;
            }
            for (;;) {
                const int n = rnet_host_ice_agent_recv(link.agent, bytes, sizeof bytes);
                if (n == 0) break;
                if (n < 0) {
                    link_failed(link);
                    break;
                }
                moved = true;
                const size_t size = static_cast<size_t>(n);
                if (size >= rtt_magic_len && !std::memcmp(bytes, rtt_magic, rtt_magic_len)) continue;
                if (host) {
                    // The seat is the link it arrived on, never what the packet claims.
                    if (!rnet_packet_source_valid(bytes, size, magic, session_id, link.session_slot,
                                                  slot_count)) {
                        ++link.rejected;
                        continue;
                    }
                    send_to_peers(bytes, size, i);  // relay to the other guests
                }
                ++link.received;
                if (rnet_packet_pipe_send(pipe, bytes, size) != n) {
                    pipe_failed();
                    return moved;
                }
                ++to_game;
            }
        }
        return moved;
    }

    void run() {
        while (!stopping) {
            const bool moved = pass();
            const auto stats = rnet_packet_pipe_stats(pipe);
            const unsigned peak = stats.peak_in > stats.peak_out ? stats.peak_in : stats.peak_out;
            if (peak > 256 && peak >= reported_peak * 2) {
                reported_peak = peak;
                std::fprintf(stderr,"netplay bridge: pipe backlog peak in=%u out=%u ms=%llu\n",
                             stats.peak_in, stats.peak_out, static_cast<unsigned long long>(GetTickCount64()));
            }
            if (!moved && !stopping) Sleep(1);
        }
    }
};

namespace {

std::string ice_reason() {
    const char* why = rnet_lobby_ice_launch_error();
    return why && why[0] ? why : "no connection was established in the lobby";
}

}  // namespace

BridgePtr open(const RecompLauncherCNetplayLaunch& match, std::string& child_input,
                             std::string& child_output) {
    BridgePtr bridge(new Bridge);
    Bridge& b = *bridge;
    rnet_lobby_set_match_active(1);
    RNetConfig defaults;
    rnet_config_init_defaults(&defaults);  // the game keeps the default protocol magic
    b.magic = defaults.protocol_magic;
    b.session_id = match.session_id;
    b.slot_count = match.player_count;
    b.host = rnet_lobby_is_host() != 0;
    if (b.host) {
        RNetLobbyIceSeat seats[RNET_HOST_ICE_MAX_PEERS];
        const int count = rnet_lobby_ice_take_hub(seats, RNET_HOST_ICE_MAX_PEERS);
        if (count < 1) throw std::runtime_error("No guest is connected to you: " + ice_reason());
        for (int i = 0; i < count; ++i) {
            Link& link = b.links[b.link_count++];
            link.agent = seats[i].agent;
            link.lobby_slot = seats[i].lobby_slot;
            for (int slot = 1; slot < match.player_count; ++slot)
                if (match.slot_port_valid && match.slot_port[slot] == seats[i].lobby_slot)
                    link.session_slot = slot;
            if (link.session_slot < 0)
                throw std::runtime_error("A connected guest is not in this match's seat table.");
        }
        for (int slot = 1; slot < match.player_count; ++slot) {
            bool linked = false;
            for (int i = 0; i < b.link_count; ++i) linked |= b.links[i].session_slot == slot;
            if (!linked)
                throw std::runtime_error("Player " + std::to_string(slot + 1) +
                                         " has no connection to you.");
        }
    } else {
        RNetIceAgent* agent = rnet_lobby_ice_take_guest_agent();
        if (!agent) throw std::runtime_error("Not connected to the host: " + ice_reason());
        Link& link = b.links[b.link_count++];
        link.agent = agent;
        link.session_slot = 0;
        link.lobby_slot = match.slot_port_valid ? match.slot_port[0] : 0;
    }
    for (int i = 0; i < b.link_count; ++i) {
        RNetHostIceAgentInfo info;
        if (rnet_host_ice_agent_info(b.links[i].agent, &info))
            std::snprintf(b.links[i].path, sizeof b.links[i].path, "%s", info.path);
    }

    // Two one-way pipes. The child's ends are inheritable; ours are not.
    // The adapter buffers bursts beyond the kernel pipe capacity on either end.
    constexpr DWORD kPipeBytes = 1u << 20;
    SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
    HANDLE to_child_read = nullptr, to_child_write = nullptr;
    HANDLE from_child_read = nullptr, from_child_write = nullptr;
    if (!CreatePipe(&to_child_read, &to_child_write, &inherit, kPipeBytes))
        throw std::runtime_error("Could not create the match pipe.");
    b.child_input = to_child_read;
    if (!CreatePipe(&from_child_read, &from_child_write, &inherit, kPipeBytes)) {
        CloseHandle(to_child_write);
        throw std::runtime_error("Could not create the match pipe.");
    }
    b.child_output = from_child_write;
    b.pipe = rnet_packet_pipe_open_buffered(reinterpret_cast<uintptr_t>(from_child_read),
                                   reinterpret_cast<uintptr_t>(to_child_write), 2);
    if (!b.pipe) {
        CloseHandle(from_child_read);
        CloseHandle(to_child_write);
        throw std::runtime_error("Could not open the match pipe.");
    }
    child_input = std::to_string(reinterpret_cast<uintptr_t>(to_child_read));
    child_output = std::to_string(reinterpret_cast<uintptr_t>(from_child_write));

    std::string links;
    for (int i = 0; i < b.link_count; ++i)
        links += (i ? ", " : "") + std::string("seat ") + std::to_string(b.links[i].lobby_slot + 1) +
                 " -> P" + std::to_string(b.links[i].session_slot + 1) + " (" +
                 (b.links[i].path[0] ? b.links[i].path : "unknown") + ")";
    std::fprintf(stderr, "netplay bridge: %s session %u, %d players, relaying %s\n",
                 b.host ? "host" : "guest", static_cast<unsigned>(b.session_id), b.slot_count,
                 links.c_str());
    return bridge;
}

void start(Bridge& b) {
    // The game process holds its own copies now.
    CloseHandle(b.child_input);
    CloseHandle(b.child_output);
    b.child_input = b.child_output = nullptr;
    b.timer_raised = timeBeginPeriod(1) == TIMERR_NOERROR;  // 1 ms relay polling
    b.worker = std::thread([&b] { b.run(); });
}

void close(BridgePtr& bridge) {
    if (!bridge) return;
    Bridge& b = *bridge;
    b.stopping = true;
    if (b.worker.joinable()) b.worker.join();
    // After child exit the reader may have queued a final BYE before EOF.
    // Only this caller owns the links and pipe once the worker has joined.
    rnet_u8 pending[RNET_PACKET_PIPE_MAX];
    for (;;) {
        int n = rnet_packet_pipe_recv(b.pipe, pending, sizeof pending);
        if (n <= 0) break;
        b.send_to_peers(pending, static_cast<size_t>(n), -1);
        ++b.from_game;
    }
    if (b.timer_raised) timeEndPeriod(1);
    b.timer_raised = false;
    std::string links;
    for (int i = 0; i < b.link_count; ++i) {
        const Link& link = b.links[i];
        char row[160];
        std::snprintf(row, sizeof row, "%sseat %d %s rx=%llu tx=%llu rejected=%llu", i ? "; " : "",
                      link.lobby_slot + 1, link.alive ? "up" : "FAILED", link.received, link.sent,
                      link.rejected);
        links += row;
    }
    log_match_pipe_history(b.pipe,"netplay bridge:");
    const auto stats = rnet_packet_pipe_stats(b.pipe);
    std::fprintf(stderr, "netplay bridge: peak in=%u out=%u datagrams\n", stats.peak_in, stats.peak_out);
    std::fprintf(stderr, "netplay bridge: ended (%s); game->net %llu, net->game %llu; %s\n",
                 b.end_reason, b.from_game, b.to_game, links.c_str());
    bridge.reset();
}

#else

class Bridge {};

BridgePtr open(const RecompLauncherCNetplayLaunch&, std::string&, std::string&) {
    throw std::runtime_error("Online matches need the Windows build of this title.");
}
void start(Bridge&) {}
void close(BridgePtr& bridge) { bridge.reset(); }

#endif

void BridgeDeleter::operator()(Bridge* bridge) const { delete bridge; }

}  // namespace gcnllr::netplay_bridge
