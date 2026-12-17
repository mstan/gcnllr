// SPDX-License-Identifier: MIT
#pragma once

// Launcher adapter between recomp-ui's per-player fields and the GameCube
// controller profile. recomp-input-core owns device selection, physical
// transfer and reconnect resolution; this file maps only the launcher's
// field layout, its instance-plus-one convention and the handheld port's
// GBA key subset.
#include "gamecube_input.hpp"
#include "../gba/reader_controls.hpp"
#include "recomp_launcher.h"

#include <algorithm>
#include <memory>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace gcnllr::controllers {
namespace input = gcnllr::gamecube_input;

struct Policy {
    std::unique_ptr<ri_context, decltype(&ri_destroy)> context{nullptr, ri_destroy};
    // Seeds the core with the saved profile and the live device snapshot.
    Policy(const input::Profile& profile, const std::vector<ri_device>& devices)
        : context(ri_create(unsigned(profile.size()), input::ControlCount, nullptr, nullptr), ri_destroy) {
        if (!context)
            throw std::runtime_error("The controller settings could not be applied.");
        ri_update(context.get(), devices.data(), std::min(devices.size(), size_t(RI_MAX_DEVICES)), nullptr, 0);
        if (!ri_restore(context.get(), profile.data(), profile.size()))
            throw std::runtime_error("The controller settings could not be applied.");
    }
    ri_player player(unsigned port) const {
        ri_player result{};
        ri_get_player(context.get(), port, &result);
        return result;
    }
};

inline void read(RecompLauncherCSettings& settings, const input::Profile& profile,
                 const std::vector<ri_device>& devices, int reader_port=-1, size_t first=0) {
    static_assert(input::ControlCount <= RECOMP_LAUNCHER_MAX_BINDINGS);
    const Policy policy(profile, devices);
    for (size_t local = 0; local < profile.size(); ++local) {
        const size_t i = first + local;
        const ri_player port = policy.player(unsigned(local));
        if (port.sources & RI_SOURCE_GAMEPAD) {
            settings.player_src[i] = 2;
            SDL_snprintf(settings.player_gamepad_name[i], sizeof(settings.player_gamepad_name[i]), "%s", port.name);
            SDL_snprintf(settings.player_gamepad_guid[i], sizeof(settings.player_gamepad_guid[i]), "%s", port.guid);
            uint32_t id;
            if (ri_player_device_id(policy.context.get(), unsigned(local), &id))
                settings.player_gamepad_instance[i] = id + 1;
        } else if (port.sources & RI_SOURCE_KEYBOARD) {
            settings.player_src[i] = 1;
        }
        const bool handheld = int(i) == reader_port;
        const auto count = handheld ? reader::controls.size() : size_t(input::ControlCount);
        for (size_t b = 0; b < count; ++b) {
            const size_t index = handheld ? size_t(reader::controls[b]) : b;
            settings.player_key_bind[i][b] = port.key_binding[index];
            settings.player_pad_bind[i][b] = int(port.pad_binding[index]);
        }
    }
}

inline void apply(input::Profile& profile, const RecompLauncherCSettings& settings,
                  const std::vector<ri_device>& devices, int reader_port=-1, size_t first=0) {
    const Policy policy(profile, devices);
    ri_context* context = policy.context.get();
    std::vector<uint32_t> assigned;
    for (size_t local = 0; local < profile.size(); ++local) {
        const size_t i = first + local;
        const unsigned port = unsigned(local);
        ri_player next = policy.player(port);
        const bool handheld = int(i) == reader_port;
        const auto count = handheld ? reader::controls.size() : size_t(input::ControlCount);
        if (handheld) {
            std::fill(std::begin(next.key_binding), std::end(next.key_binding), uint16_t(0));
            std::fill(std::begin(next.pad_binding), std::end(next.pad_binding), 0u);
        }
        for (size_t b = 0; b < count; ++b) {
            const size_t index = handheld ? size_t(reader::controls[b]) : b;
            const int key = settings.player_key_bind[i][b];
            const int pad = settings.player_pad_bind[i][b];
            next.key_binding[index] = key > 0 && key < SDL_SCANCODE_COUNT ? uint16_t(key) : 0;
            next.pad_binding[index] = pad > 0 ? uint32_t(pad) : 0;
        }
        const std::string_view selected_guid = settings.player_gamepad_guid[i];
        if (settings.player_src[i] != 2) {
            next.sources = settings.player_src[i] == 1 ? RI_SOURCE_KEYBOARD : RI_SOURCE_NONE;
            next.guid[0] = next.physical_key[0] = next.name[0] = 0;
            if (!ri_configure(context, port, &next))
                throw std::runtime_error("The controller settings could not be applied.");
            continue;
        }
        // A live selection is a deliberate assignment; the core transfers that
        // physical pad from any other seat. When two seats in one row name the
        // same pad, the first keeps it and the later seat keeps the identity
        // unconnected, as before. A model chosen while disconnected keeps only
        // its GUID until exactly one unclaimed pad matches.
        const uint32_t instance = settings.player_gamepad_instance[i];
        auto live = std::find_if(devices.begin(), devices.end(), [&](const ri_device& device) {
            return instance == device.id + 1 && selected_guid == device.guid;
        });
        const bool duplicate = live != devices.end() &&
            std::find(assigned.begin(), assigned.end(), live->id) != assigned.end();
        if (duplicate) {
            input::copy_text(next.guid, sizeof(next.guid), live->guid);
            input::copy_text(next.physical_key, sizeof(next.physical_key), live->physical_key);
            input::copy_text(next.name, sizeof(next.name), live->name);
            next.name_custom = 0;
            live = devices.end();
        } else if (selected_guid != next.guid || !(next.sources & RI_SOURCE_GAMEPAD)) {
            input::copy_text(next.guid, sizeof(next.guid), selected_guid);
            next.physical_key[0] = next.name[0] = 0;
            next.name_custom = 0;
        }
        next.sources = RI_SOURCE_GAMEPAD;
        if (!ri_configure(context, port, &next) ||
            (live != devices.end() && !ri_assign(context, port, RI_SOURCE_GAMEPAD, live->id)))
            throw std::runtime_error("The controller settings could not be applied.");
        if (live != devices.end())
            assigned.push_back(live->id);
        // Record the physical identity the core resolved, so the runtime and
        // the next launch reconnect this exact pad rather than its model.
        uint32_t id;
        next = policy.player(port);
        if (!next.physical_key[0] && ri_player_device_id(context, port, &id)) {
            const auto resolved = std::find_if(devices.begin(), devices.end(),
                [&](const ri_device& device) { return device.id == id; });
            if (resolved != devices.end() && resolved->physical_key[0]) {
                input::copy_text(next.physical_key, sizeof(next.physical_key), resolved->physical_key);
                if (!ri_configure(context, port, &next))
                    throw std::runtime_error("The controller settings could not be applied.");
            }
        }
    }
    for (size_t local = 0; local < profile.size(); ++local)
        profile[local] = policy.player(unsigned(local));
}
}  // namespace gcnllr::controllers
