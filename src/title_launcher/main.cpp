// SPDX-License-Identifier: MIT
#include "build_config.h"
#include "controller_settings.h"
#include "gamecube_outputs.hpp"
#include "gamecube_memory_cards.hpp"
#include "keyboard_mouse.hpp"
#include "recomp_launcher.h"
#include "session_log.hpp"
#include "sha256.h"
#include <recomp_image/nintendo_disc.hpp>
#if GCNLLR_TITLE_NETPLAY
#include "netplay_bridge.hpp"
#include "recomp_netplay_host.h"
#endif
#include <SDL3/SDL.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <SDL3/SDL_main.h>
#endif

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iterator>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
namespace fs = std::filesystem;
namespace mk = gcnllr::keyboard_mouse;
constexpr bool pad_aim = !title_mouse_actions.empty() && !title_mouse_wheel;
static_assert(!title_mouse_wheel || title_mouse_actions.size() == 4);
static_assert(!pad_aim || title_mouse_actions.size() == mk::PadActionCount);
constexpr int mouse_action_count = pad_aim ? int(mk::PadActionCount) : int(mk::ActionCount);

const auto& mouse_actions() {
    static const auto catalog = [] {
        auto result = mk::actions;
        for (size_t i = 0; i < title_mouse_actions.size(); ++i) {
            const auto& item = title_mouse_actions[i];
            auto& action = result[(title_mouse_wheel ? size_t(mk::PowerBeam) : 0) + i];
            action = {item.id, item.label, item.group, {}};
            if (!mk::parse_bindings(item.bindings, action.initial))
                throw std::runtime_error("Invalid default mouse or keyboard binding.");
        }
        return result;
    }();
    return catalog;
}

mk::Settings mouse_defaults() {
    mk::Settings result;
    result.pad_layout = pad_aim;
    result.sensitivity = title_mouse_sensitivity;
    for (int i = 0; i < mouse_action_count; ++i)
        result.bindings[i] = mouse_actions()[i].initial;
    return result;
}
std::string runtime_directory;
constexpr char diagnostics_id[] = "gcn.gameplay-diagnostics";
constexpr char widescreen_id[] = "gcn.widescreen";
constexpr char supersampling_id[] = "gcn.supersampling";
constexpr char interpolation_id[] = "gcn.frame-interpolation";
constexpr char keyboard_mouse_id[] = "gcn.mouse-keyboard";
constexpr bool default_interpolation = title_default_interpolation_fps != title_native_fps;
constexpr int default_presentation_rate = default_interpolation ? title_default_interpolation_fps : 0;
constexpr int default_supersampling = title_default_scale > 1 ? title_default_scale : 2;
constexpr int default_handheld_supersampling = default_handheld_scale > 1 ? default_handheld_scale : 2;

std::string absolute_host_path(const std::string& value) {
#ifdef _WIN32
    const auto separator = [](char c) { return c == '/' || c == '\\'; };
    // MinGW's filesystem::absolute can replace a UNC server root with the
    // current drive. A network path is already absolute; retain its spelling.
    if (value.size() >= 2 && separator(value[0]) && separator(value[1]))
        return value;
#endif
    return fs::absolute(fs::u8path(value)).u8string();
}

struct Choice {
    int value;
    const char* token;
    const char* label;
};
constexpr Choice aspect_choices[]{
    {0, "fit", "Fit to screen"}, {16, "16:9", "16:9"}, {21, "21:9", "21:9"}, {32, "32:9", "32:9"},
};
constexpr Choice multiplayer_aspect_choices[]{
    {4, "4:3", "4:3"}, {16, "16:9", "16:9"}, {21, "21:9", "21:9"}, {32, "32:9", "32:9"},
};
constexpr int default_multiplayer_aspect = 16;
constexpr Choice supersampling_choices[]{{2, "2", "2×"}, {3, "3", "3×"}, {4, "4", "4×"}};

void load_scale(std::istream& file, bool& enabled, int& scale) {
    int saved;
    if (!(file >> saved)) return;
    if (saved == 1) {
        // Older profiles could select native while the mod was enabled.
        enabled = false;
        scale = 2;
    } else if (saved >= 2 && saved <= 4) {
        scale = saved;
    }
}
constexpr Choice rate_choices[]{
    {0, "display", "Display refresh"},
#if GCNLLR_TITLE_NATIVE_FPS < 60
    {60, "60", "60 fps"},
#endif
#if GCNLLR_TITLE_NATIVE_FPS < 120
    {120, "120", "120 fps"},
#endif
    {144, "144", "144 fps"},
    {165, "165", "165 fps"},
    {240, "240", "240 fps"},
};

void load_choice(std::istream& file, int& value, const Choice* begin, const Choice* end) {
    int saved;
    if (file >> saved && std::any_of(begin, end, [=](const Choice& choice) { return choice.value == saved; }))
        value = saved;
}

template <size_t Size>
void copy(char (&target)[Size], std::string_view text) {
    SDL_strlcpy(target, std::string(text).c_str(), Size);
}

constexpr auto lan_id = "title.local-lan";
// Each entry is a consecutive range of launcher players, starting at port 1.
// The original LAN menu shares a 1, 2 or 4 view division across all systems.
struct LanLayout {
    int count = 2;
    bool coop = false;
    static constexpr int maximum = title_lan_karts ? title_lan_karts : 2;
    static constexpr int offered = title_lan_choices ? title_lan_choices : 2;
    int ports() const {
        if (!title_lan_karts) return 4;
        const int views = title_lan_karts/count;
        return std::min(4, (views >= 4 ? 4 : views >= 2 ? 2 : 1) * (coop ? 2 : 1));
    }
    int players() const { return count * ports(); }
    int required(unsigned connected, std::string* message=nullptr) const {
        int missing = 0;
        for (int start=0; start<players(); start+=ports()) {
            unsigned row = (connected >> start) & ((1u << ports())-1);
            int need = 1;
            for (int p=1; p<ports(); ++p)
                if (row & (1u << p)) need = p+1;
            if (coop) need += need%2;
            std::string port_list, player_list;
            for (int p=0; p<need; ++p) {
                if (row & (1u << p)) continue;
                if (!missing) missing = start+p+1;
                if (!message) return missing;
                if (!port_list.empty()) {
                    port_list += "+";
                    player_list += "+";
                }
                port_list += std::to_string(p+1);
                player_list += "P" + std::to_string(start+p+1);
            }
            if (!port_list.empty()) {
                *message += message->empty() ? "Assign controllers to " : ", ";
                *message += "GC" + std::to_string(start/ports()+1) +
                            (port_list.size()>1 ? " ports " : " port ") + port_list + " (" + player_list + ")";
            }
        }
        if (missing && message) *message += ".";
        return missing;
    }
    std::string guide() const {
        std::string s = "Fill ports in order on each GameCube. ";
        if (coop) s += ports()==4 ? "Pair ports 1+2 for one kart and 3+4 for a second. The first pair is required."
                                 : "Both ports are required. Each pair shares one kart.";
        else s += "Port 1 is required. Each player drives one kart.";
        for (int i=0; i<count; ++i) {
            s += "\nGameCube " + std::to_string(i+1) + "    P" + std::to_string(i*ports()+1);
            if (ports()>1) s += "-P"+std::to_string((i+1)*ports())+"     ports 1-"+std::to_string(ports());
            else s += "     port 1";
        }
        return s;
    }
};
const bool has_lan = std::any_of(title_mods.begin(), title_mods.end(),
    [](const auto& item){ return std::string_view(item.id) == lan_id; });
std::string output_id(int i) {
    return (i%2 ? "display-" : "audio-") + std::to_string(i/2+1);
}
int output_index(const char* option) {
    for(int i=0; option && i<2*LanLayout::maximum; ++i)
        if(output_id(i)==option) return i;
    return -1;
}
const auto& output_choices(int i) {
    static const auto audio=gcnllr::outputs::devices(true);
    static const auto monitors=gcnllr::outputs::devices(false);
    return i%2 ? monitors : audio;
}

struct Profile {
    LanLayout lan;
    std::vector<std::string> outputs = std::vector<std::string>(2*LanLayout::maximum,"default");
    int lan_views = 1;
    unsigned live_lan_ports = 0;
    bool local_lan() const { return has_lan && enabled_title_mods.count(lan_id); }
    std::string directory;
    std::string disc;
    std::string bios;
    bool diagnostics = true;
    bool widescreen = true;
    bool handheld_widescreen = true;
    int handheld_aspect = 0;
    bool handheld_supersampling = default_handheld_scale > 1;
    int handheld_scale = default_handheld_supersampling;
    bool solo_pad = false;
    bool accessory_enabled = false;
    std::string reader_rom;
    std::array<RecompLauncherCPeripheral,4> cartridges{};
    bool reader_controls_saved=false;
    unsigned local_handheld_mask = (1u << handheld_ports) - 1u;
    bool handheld_interpolation = default_handheld_interpolation;
    bool supersampling = title_default_scale > 1;
    bool interpolation = default_interpolation;
    int interpolation_rate = default_presentation_rate;
    int supersampling_scale = default_supersampling;
    int widescreen_aspect = 0;
    int multiplayer_aspect = default_multiplayer_aspect;
    bool use_keyboard_mouse = !pad_aim;
    mk::Settings keyboard_mouse = mouse_defaults();
    std::array<std::string, 2> card_paths;
    std::array<bool, 2> card_enabled{true, true};
    std::set<std::string> enabled_title_mods;

    fs::path settings() const { return fs::u8path(directory) / "launcher.cfg"; }
    fs::path sensitivity_path() const { return fs::u8path(directory) / mk::sensitivity_file; }
    void refresh_sensitivity() {
        keyboard_mouse.sensitivity = mk::load_sensitivity(sensitivity_path(), keyboard_mouse.sensitivity);
    }

    void load() {
        std::ifstream file(settings());
        if (!file)
            return;
        std::string image_path, bios_path;
        bool record;
        if (file >> std::quoted(image_path) >> std::quoted(bios_path) >> record) {
            disc = image_path;
            bios = bios_path;
            diagnostics = record;
            bool fit;
            if (file >> fit)
                widescreen = fit;
            bool scale;
            if (file >> scale)
                supersampling = scale;
            bool smooth;
            if (file >> smooth)
                interpolation = smooth;
            // Older launchers also offered the native rate in the list.
            // Retain its behavior and leave a usable target for re-enabling.
            if (int rate; file >> rate) {
                if (rate == title_native_fps)
                    interpolation = false;
                else if (std::any_of(std::begin(rate_choices), std::end(rate_choices),
                                     [rate](const Choice& choice) { return choice.value == rate; }))
                    interpolation_rate = rate;
            }
            load_scale(file, supersampling, supersampling_scale);
            load_choice(file, widescreen_aspect, std::begin(aspect_choices), std::end(aspect_choices));
            bool mouse;
            if (file >> mouse) {
                std::string bindings;
                std::getline(file, bindings);
                std::istringstream encoded(bindings);
                mk::Settings saved = mouse_defaults();
                if (saved.load(encoded) && saved.pad_layout == pad_aim) {
                    // An explicit slider choice has its own file, including
                    // when the player deliberately chooses the old default.
                    if (saved.sensitivity == mk::default_sensitivity)
                        saved.sensitivity = title_mouse_sensitivity;
                    keyboard_mouse = saved;
                    use_keyboard_mouse = mouse;
                }
            }
            load_choice(file, multiplayer_aspect, std::begin(multiplayer_aspect_choices),
                        std::end(multiplayer_aspect_choices));
            for (size_t slot = 0; slot < card_paths.size(); ++slot) {
                bool enabled;
                std::string path;
                if (!(file >> enabled >> std::quoted(path)))
                    break;
                card_enabled[slot] = enabled;
                card_paths[slot] = std::move(path);
            }
            std::string tag, id;
            while (file >> tag >> id) {
                if (tag == "gba-game" && id.size()==1 && id[0]>='1' && id[0]<='4') {
                    auto& c=cartridges[id[0]-'1'].config;
                    std::string rom,save;
                    if (!(file >> c.kind >> std::quoted(rom) >> std::quoted(save))) break;
                    c.kind=c.kind==1;
                    if (rom.size()<sizeof(c.image_path)) std::strcpy(c.image_path,rom.c_str());
                    if (save.size()<sizeof(c.save_path)) std::strcpy(c.save_path,save.c_str());
                    continue;
                }
                if (tag == "reader" && id == "controls") {
                    reader_controls_saved = true;
                    continue;
                }
                if (tag == "reader" && id == "files") {
                    file >> std::quoted(reader_rom);
                    std::string former_card;
                    std::getline(file, former_card);
                    continue;
                }
                if (tag == "handheld-aspect") {
                    if (id == "0" || id == "1") {
                        handheld_widescreen = id == "1";
                        load_choice(file, handheld_aspect, std::begin(aspect_choices), std::end(aspect_choices));
                    } else break;
                    continue;
                }
                if (tag == "accessory" && (id == "0" || id == "1")) {
                    accessory_enabled = id == "1";
                    continue;
                }
                if (tag == "controller-type" && (id == "gba" || id == "gamecube")) {
                    solo_pad = solo_pad_supported && id == "gamecube";
                    continue;
                }
                if (tag == "handheld-count" && (id == "0" || id == "1")) {
                    // Ignore legacy counts without losing the saved display options that follow.
                    int ignored;
                    file >> ignored;
                    continue;
                }
                if (tag == "handheld-scale" && (id == "0" || id == "1")) {
                    handheld_supersampling = id == "1";
                    load_scale(file, handheld_supersampling, handheld_scale);
                    continue;
                }
                if (tag == "handheld-interpolation" && (id == "0" || id == "1")) {
                    handheld_interpolation = id == "1";
                    continue;
                }
                if (tag == "lan-count" && id.size()==1 && id[0]>='2' && id[0]<='0'+LanLayout::maximum) {
                    lan.count=id[0]-'0';
                    continue;
                }
                if (tag == "lan-coop") {
                    lan.coop=title_lan_karts && id=="1";
                    continue;
                }
                if (tag == "lan-output") {
                    std::string key;
                    file >> key;
                    const int i=output_index(id.c_str());
                    if (i>=0 && key.size()<40) outputs[i]=key;
                    continue;
                }
                if (tag != "title-mod") break;
                for (const auto& spec : title_mods)
                    if (id == spec.id)
                        enabled_title_mods.insert(id);
            }
        }
        refresh_sensitivity();
    }

    bool save() const {
        const fs::path current = settings();
        fs::path pending = current;
        pending += "." + std::to_string(SDL_GetPerformanceCounter()) + ".tmp";
        std::ofstream file(pending);
        file << std::quoted(disc) << '\n' << std::quoted(bios) << '\n'
             << diagnostics << '\n' << widescreen << '\n' << supersampling << '\n'
             << interpolation << '\n' << interpolation_rate << '\n'
             << supersampling_scale << '\n' << widescreen_aspect << '\n'
             << use_keyboard_mouse << ' ';
        keyboard_mouse.write(file);
        file << '\n' << multiplayer_aspect << '\n';
        for (size_t slot = 0; slot < card_paths.size(); ++slot)
            file << card_enabled[slot] << ' ' << std::quoted(card_paths[slot]) << '\n';
        for (const auto& id : enabled_title_mods)
            file << "title-mod " << id << '\n';
        if(has_lan) {
            file << "lan-count " << lan.count << "\nlan-coop " << lan.coop << '\n';
            for(int i=0;i<2*LanLayout::maximum;++i)
                file << "lan-output " << output_id(i) << ' ' << outputs[i] << '\n';
        }
        if (optional_handheld)
            file << "accessory " << accessory_enabled << '\n';
        if (game_cartridges) for (size_t i=0;i<cartridges.size();++i) {
            const auto& c=cartridges[i].config;
            file << "gba-game " << i+1 << ' ' << c.kind << ' ' << std::quoted(c.image_path)
                 << ' ' << std::quoted(c.save_path) << '\n';
        }
        if (reader_supported && reader_controls_saved) file << "reader controls\n";
        if (reader_supported)
            file << "reader files " << std::quoted(reader_rom) << '\n';
        if (solo_pad_supported)
            file << "controller-type " << (solo_pad ? "gamecube" : "gba") << '\n';
        if (handheld_widescreen_supported)
            file << "handheld-aspect " << handheld_widescreen << ' ' << handheld_aspect << '\n';
        if (handheld_ports) {
            file << "handheld-scale " << handheld_supersampling << ' ' << handheld_scale << '\n';
            file << "handheld-interpolation " << handheld_interpolation << '\n';
        }
        file.close();
        if (file && SDL_RenamePath(pending.u8string().c_str(), current.u8string().c_str()))
            return true;
        std::error_code error;
        fs::remove(pending, error);
        return false;
    }
};

bool input_hash(const fs::path& path, std::string_view expected, std::streamoff size) {
    std::ifstream file(path, std::ios::binary | std::ios::ate);
    if (!file || file.tellg() != size)
        return false;
    std::vector<uint8_t> data(static_cast<size_t>(size));
    if (!file.seekg(0) || !file.read(reinterpret_cast<char*>(data.data()), size))
        return false;
    std::array<uint8_t, 32> hash;
    recompui_sha256_compute(data.data(), data.size(), hash.data());
    constexpr char hex[] = "0123456789abcdef";
    for (size_t i = 0; i < hash.size(); ++i)
        if (expected[2 * i] != hex[hash[i] >> 4] || expected[2 * i + 1] != hex[hash[i] & 15])
            return false;
    return true;
}

int verify_bios(const char* path, RecompLauncherCBiosVerify* out) {
    if (!path || !*path) {
        copy(out->detail, "Choose your GameCube ipl.bin.");
        return 1;
    }
    const fs::path ipl = fs::u8path(path);
    if (!input_hash(ipl, ipl_sha256, 2097152)) {
        copy(out->detail, "Select the matching GameCube ipl.bin.");
    } else {
        out->ok = 1;
        copy(out->detail, "GameCube firmware verified");
    }
    return 1;
}

std::string player_python(const fs::path& base) {
#ifdef _WIN32
    return (base/"engine/python/pythonw.exe").u8string();
#else
    const auto local = base/"engine/python/bin/python3";
    return fs::is_regular_file(local) ? local.u8string() : "python3";
#endif
}

// Use the same image validation as Play. A failed replacement leaves the
// previous pair and its readiness intact.
std::string reader_error(const char* path) {
    const auto base=fs::u8path(SDL_GetBasePath());
    const auto python=player_python(base);
    const auto tool=(base/"engine/tools/gba_client.py").u8string();
    const char* args[]={python.c_str(),"-I","-B",tool.c_str(),"rom",path,reader_sha256,nullptr};
    SDL_Process* child=SDL_CreateProcess(args,true);
    if (!child) return "Cannot open the cartridge reader.";
    size_t length=0;
    int code=1;
    auto* data=static_cast<char*>(SDL_ReadProcess(child,&length,&code));
    std::string error;
    if (code!=0) error=data && length && length<256 ? std::string(data,length) : "Cannot verify this file.";
    SDL_free(data);
    SDL_DestroyProcess(child);
    return error;
}

// Validation is shared with Play. The game profile owns both file choices,
// including while the port is temporarily switched back to a pad.
bool cartridge_status(RecompLauncherCPeripheral& slot,const RecompLauncherCPeripheralConfig& c,
                      char* error=nullptr,size_t capacity=0) {
    std::string message;
    bool ready=!c.kind;
    bool verified=false;
    if (c.kind && (*c.image_path || *c.save_path)) {
        const auto base=fs::u8path(SDL_GetBasePath());
        const auto python=player_python(base);
        const auto tool=(base/"engine/tools/gba_client.py").u8string();
        const auto title=(base/"title.json").u8string();
        const char* args[]={python.c_str(),"-I","-B",tool.c_str(),"game",title.c_str(),
                            c.image_path,c.save_path,nullptr};
        int code=1;
        if (SDL_Process* child=SDL_CreateProcess(args,true)) {
            size_t length=0;
            auto* data=static_cast<char*>(SDL_ReadProcess(child,&length,&code));
            if (data && length && length<256) message.assign(data,length);
            SDL_free(data);
            SDL_DestroyProcess(child);
        }
        if (code && message.empty()) message="Unable to verify the GBA files.";
        if (code && error && c.kind==slot.config.kind &&
            (*c.image_path && std::strcmp(c.image_path,slot.config.image_path) ||
             *c.save_path && std::strcmp(c.save_path,slot.config.save_path))) {
            std::snprintf(error,capacity,"%s",message.c_str());
            return false;
        }
        ready=!code && *c.image_path && *c.save_path;
        verified=!code && *c.image_path;
    }
    slot.cartridge_art[0]=0;
    if (verified && message.find_first_of("/\\:")==std::string::npos)
        std::snprintf(slot.cartridge_art,sizeof(slot.cartridge_art),"artwork/gba/cartridges/%s.png",message.c_str());
    if (c.kind && !ready && (message.empty() || slot.cartridge_art[0]))
        message=*c.image_path ? "Select a battery save for this cartridge." : "Choose a GBA cartridge and its save.";
    slot.ready=ready;
    std::snprintf(slot.status,sizeof(slot.status),"%s",message.c_str());
    return true;
}

void bind_cartridges(Profile& profile, RecompLauncherCGameInfo& game) {
    static const RecompLauncherCPeripheralKind kinds[]={{"GameCube controller",0},{"Game Boy Advance",0}};
    static const RecompLauncherCPeripheralKind optional[]={{"Off",0},{"Game Boy Advance",0}};
    game.peripherals=profile.cartridges.data();
    game.num_peripherals=int(profile.cartridges.size());
    game.peripheral_ctx=&profile;
    for (int i=0;i<game.num_peripherals;++i) {
        auto& slot=profile.cartridges[i];
        slot.controller_port=i+1;
        slot.label="Type";
        slot.off_when_zero=!(pad_ports & (1u<<i));
        slot.kinds=slot.off_when_zero ? optional : kinds;
        slot.num_kinds=2;
        slot.gba_kind=1;
        cartridge_status(slot,slot.config);
    }
    game.peripheral_apply=[](void* user,int port,const RecompLauncherCPeripheralConfig* c,char* err,size_t cap) {
        auto& slot=static_cast<Profile*>(user)->cartridges[port];
        return cartridge_status(slot,*c,err,cap) ? 1 : 0;
    };
}

struct ReaderSettings {
    Profile& profile;
    RecompLauncherCPeripheral slot{};
    RecompLauncherCFixedController device{};
    std::string tab_name;

    void refresh() {
        slot.ready=1;
        std::string status;
        if (profile.accessory_enabled) {
            status=profile.reader_rom.empty() ? "Choose a U.S. ROM to play."
                                             : reader_error(profile.reader_rom.c_str());
            slot.ready=status.empty();
        }
        std::snprintf(slot.status,sizeof(slot.status),"%s",status.c_str());
    }

    void bind(RecompLauncherCGameInfo& game) {
        static const RecompLauncherCPeripheralKind kinds[]={{"None",0},{"e-Reader",0}};
        // The reader has a physical input assignment but never adds a
        // second GameCube pad or an extra network seat.
        game.num_players=handheld_ports;
        device.binding_labels=gcnllr::reader::labels;
        device.binding_count=int(gcnllr::reader::controls.size());
        device.port=handheld_ports-1;
        tab_name="Player "+std::to_string(handheld_ports);
        device.name=tab_name.c_str();
        device.image_path="assets/img/pad_gba.tga";
        game.controller_port_mask=(1u << handheld_ports)-1u;
        game.fixed_controller=&device;
        slot.controller_port=handheld_ports;
        slot.label="Type";
        slot.kinds=kinds;
        slot.num_kinds=2;
        slot.reader_kind=1;
        slot.config.kind=profile.accessory_enabled;
        std::snprintf(slot.config.image_path,sizeof(slot.config.image_path),"%s",profile.reader_rom.c_str());
        refresh();
        game.peripherals=&slot;
        game.num_peripherals=1;
        game.peripheral_ctx=this;
        game.peripheral_apply=[](void* user,int,const RecompLauncherCPeripheralConfig* next,char* error,size_t cap) {
            auto& self=*static_cast<ReaderSettings*>(user);
            auto& profile=self.profile;
            std::string problem;
            if (next->image_path[0] && profile.reader_rom!=next->image_path)
                problem=reader_error(next->image_path);
            if (!problem.empty()) {
                std::snprintf(error,cap,"%s",problem.c_str());
                return 0;
            }
            profile.accessory_enabled=next->kind==1;
            profile.reader_rom=next->image_path;
            self.refresh();
            return 1;
        };
    }
};

using DiscHeader = std::array<unsigned char, 0x440>;

bool read_disc_header(const char* path, DiscHeader& header) {
    if (!path || !*path) return false;
    // Every GameCube container is decoded by the pinned recomp-image-core
    // Nintendo profile. The picker reads only the logical disc header.
    try {
        recomp_image::NintendoDisc disc(fs::u8path(path));
        if (disc.size() < header.size()) return false;
        disc.read_into(0, header.data(), header.size());
        return true;
    } catch (const std::exception&) {
        return false;
    }
}

// Per-user NKit verification stamps, shared with Play's disc reader.
fs::path disc_verification_cache;

// Admission of a newly chosen disc. An NKit image is checked once against the
// CRC32 NKit recorded from the original disc; the stamp lets later opens of
// the unchanged file skip the check. Other containers need no full read here.
int prepare_selected_disc(const char* source, char* out, size_t out_cap, char* error, size_t error_cap,
                          RecompLauncherCPrepareReportFn report, void* report_ctx) {
    try {
        recomp_image::NintendoDisc::Options options;
        options.verification_cache = disc_verification_cache;
        recomp_image::NintendoDisc disc(fs::u8path(source), options);
        if (!disc.restore_verified()) {
            if (report && !report(report_ctx, -1.0f, "Verifying disc\xE2\x80\xA6")) return 0;
            disc.verify_restore();
        }
        if (std::strlen(source) >= out_cap) throw std::runtime_error("The disc image path is too long.");
        std::snprintf(out, out_cap, "%s", source);
        return 1;
    } catch (const std::exception& problem) {
        std::snprintf(error, error_cap, "%s", problem.what());
        return 0;
    }
}

int verify_disc(const char* path, RecompLauncherCDiscVerify* out) {
    if (firmware_only) {
        const bool valid=path && input_hash(fs::u8path(path),ipl_sha256,2097152);
        out->iso_ok=valid;out->verdict=valid ? 1 : 3;
        copy(out->serial,"GameCube IPL");copy(out->region,"USA");
        return 1;
    }
    DiscHeader header{};
    if (!read_disc_header(path, header) ||
        std::memcmp(header.data(), disc_id, 6) || header[6] != disc_number ||
        header[7] != disc_revision || std::memcmp(header.data() + 28, "\xc2\x33\x9f\x3d", 4)) {
        out->verdict = 3;
        return 1;
    }
    // The room checks the mounted disc's table fingerprint before
    // allowing Host or Join. Include the DOL and FST directory fields.
    // Play verifies the original image or all original game content.
    std::array<uint8_t, 32> digest{};
    recompui_sha256_compute(header.data(), header.size(), digest.data());
    constexpr char hex[] = "0123456789abcdef";
    for (size_t i=0; i<digest.size(); ++i) {
        out->disc_fp[2*i]=hex[digest[i]>>4];
        out->disc_fp[2*i+1]=hex[digest[i]&15];
    }
    out->disc_fp[2*digest.size()]='\0';
    out->iso_ok = 1;
    out->netplay_ok = 1;
    out->verdict = 1;
    copy(out->serial, disc_id);
    copy(out->region, "USA");
    return 1;
}

int persist_setup(void* context, const char* disc, const char* bios) {
    auto& profile = *static_cast<Profile*>(context);
    Profile proposed = profile;
    proposed.disc = disc ? disc : "";
    proposed.bios = bios ? bios : "";
    if (!proposed.save())
        return 1;
    profile = std::move(proposed);
    return 0;
}

struct ModOption {
    const char* id;
    const char* label;
    const char* description;
    int Profile::*value;
    int default_value;
    const Choice* choices;
    size_t count;

    const Choice& selected(int selected_value) const {
        const auto end = choices + count;
        const auto found = std::find_if(choices, end, [=](const Choice& choice) {
            return choice.value == selected_value;
        });
        return found == end ? choices[0] : *found;
    }
};

constexpr ModOption widescreen_option{
    "aspect", "Aspect ratio", "Fit to screen follows the game window. Presets keep a fixed aspect ratio.",
    &Profile::widescreen_aspect, 0, aspect_choices, std::size(aspect_choices)};
constexpr ModOption handheld_aspect_option{
    "aspect", "Aspect ratio", "Fit to screen follows each handheld window separately. Presets apply to all handhelds.",
    &Profile::handheld_aspect, 0, aspect_choices, std::size(aspect_choices)};
constexpr ModOption multiplayer_aspect_option{
    "multiplayer-aspect", "Independent multiplayer aspect", "Choose the aspect of your own netplay view.",
    &Profile::multiplayer_aspect, default_multiplayer_aspect,
    multiplayer_aspect_choices, std::size(multiplayer_aspect_choices)};
constexpr ModOption supersampling_option{
    "scale", "Resolution scale", "Turn off Internal resolution to use native resolution.",
    &Profile::supersampling_scale, default_supersampling, supersampling_choices, std::size(supersampling_choices)};
constexpr ModOption handheld_scale_option{
    "scale", "GBA resolution scale", "Choose the internal rendering scale for all visible handhelds.",
    &Profile::handheld_scale, default_handheld_supersampling, supersampling_choices, std::size(supersampling_choices)};
constexpr ModOption interpolation_option{
    "target-fps", "Presentation rate", "Choose a target frame rate or use your display's refresh rate.",
    &Profile::interpolation_rate, default_presentation_rate, rate_choices, std::size(rate_choices)};

struct Mod {
    const char* id;
    const char* name;
    const char* description;
    bool Profile::*enabled;
    const ModOption* option = nullptr;

    bool active(const Profile& profile) const {
        return enabled ? profile.*enabled : profile.enabled_title_mods.count(id) != 0;
    }
};

const auto mods_catalog = [] {
    std::vector<Mod> mods{{diagnostics_id, "Gameplay Diagnostics",
        "Record gameplay diagnostics and supported synchronized inputs.",&Profile::diagnostics}};
    if (handheld_widescreen_supported)
        mods.insert(mods.begin(), {"gcn.handheld-widescreen", "Handheld widescreen",
            "Extend the view in each Game Boy Advance window.",
            &Profile::handheld_widescreen, &handheld_aspect_option});
    if(widescreen_supported)mods.insert(mods.begin(),{widescreen_id,
        handheld_widescreen_supported ? "Main screen widescreen" : "Widescreen",
        "Extend the game view horizontally. Choose Fit to screen or a fixed aspect ratio.",
        &Profile::widescreen,&widescreen_option});
    if (efb_supersampling)
        mods.push_back({supersampling_id, handheld_ports ? "GameCube internal resolution" : "Internal resolution",
            "Render at a higher internal resolution for sharper geometry and smoother edges.",
            &Profile::supersampling, &supersampling_option});
    if (scanout_interpolation)
        mods.push_back({interpolation_id, handheld_ports ? "GameCube frame interpolation" : "Frame interpolation",
            "Generate in-between frames for smoother motion. Turn off to use the game's native frame rate.",
            &Profile::interpolation, &interpolation_option});
    if (handheld_ports && !reader_supported) {
        mods.push_back({"gcn.handheld-supersampling", "GBA internal resolution",
            "Render the Game Boy Advance picture at a higher resolution without changing the GameCube picture.",
            &Profile::handheld_supersampling, &handheld_scale_option});
        mods.push_back({"gcn.handheld-interpolation", "GBA frame interpolation",
            "Smooth scrolling and sprite movement at up to 120 fps in all GBA windows. Game speed stays the same.",
            &Profile::handheld_interpolation});
    }
    if (keyboard_mouse_supported)
        mods.push_back({keyboard_mouse_id, "Mouse + Keyboard",
            title_mouse_help,
            &Profile::use_keyboard_mouse});
    for (const auto& spec : title_mods)
        mods.push_back({spec.id, spec.name, spec.description, nullptr});
    return mods;
}();

int mod_count(void*) { return static_cast<int>(mods_catalog.size()); }

bool is_mouse_mod(const char* package) {
    return keyboard_mouse_supported && package && !std::strcmp(package, keyboard_mouse_id);
}

int option_count(const Mod& mod, void* context) {
    if (!std::strcmp(mod.id,lan_id)) return title_lan_karts ? 2+2*static_cast<Profile*>(context)->lan.count : 4;
    if (GCNLLR_TITLE_NETPLAY && !handheld_ports && mod.option == &widescreen_option)
        return 2;
    return is_mouse_mod(mod.id) ? mouse_action_count + 2 : mod.option ? 1 : 0;
}

int mod_package(void* context, int index, RecompLauncherCModPackage* out) {
    if (index < 0 || index >= mod_count(context))
        return 0;
    const auto& mod = mods_catalog[index];
    copy(out->id, mod.id);
    copy(out->version, "1");
    copy(out->name, mod.name);
    copy(out->description, mod.description);
    out->enabled = mod.active(*static_cast<Profile*>(context));
    out->option_count = option_count(mod,context);
    return 1;
}

int mod_feature(void* context, int index, RecompLauncherCModFeature* out) {
    if (index < 0 || index >= mod_count(context))
        return 0;
    const auto& mod = mods_catalog[index];
    copy(out->id, mod.id);
    copy(out->package_id, mod.id);
    copy(out->package_version, "1");
    copy(out->package_name, mod.name);
    const char* group = "General";
    if (mod.enabled == &Profile::use_keyboard_mouse) group = "Controller";
    else if (mod.enabled == &Profile::handheld_widescreen || mod.enabled == &Profile::handheld_supersampling ||
             mod.enabled == &Profile::handheld_interpolation) group = "GBA Display";
    else if (mod.enabled == &Profile::widescreen || mod.enabled == &Profile::supersampling ||
             mod.enabled == &Profile::interpolation) group = "GameCube Display";
    copy(out->group, group);
    copy(out->name, mod.name);
    copy(out->description, mod.description);
    out->enabled = mod.active(*static_cast<Profile*>(context));
    out->option_count = option_count(mod,context);
    if (!std::strcmp(mod.id, interpolation_id) || !std::strcmp(mod.id, "gcn.handheld-interpolation"))
        out->channel = RECOMP_MOD_CHANNEL_EXPERIMENTAL;
    return 1;
}

const ModOption* option_for(const char* package, const char* option = nullptr) {
    if (!package)
        return nullptr;
    if (GCNLLR_TITLE_NETPLAY && !handheld_ports && option && !std::strcmp(package, widescreen_id) &&
        !std::strcmp(option, multiplayer_aspect_option.id))
        return &multiplayer_aspect_option;
    const auto found = std::find_if(mods_catalog.begin(), mods_catalog.end(), [=](const Mod& mod) {
        return std::strcmp(package, mod.id) == 0;
    });
    return found == mods_catalog.end() ? nullptr : found->option;
}

int mod_option(void* context, const char* package, int index, RecompLauncherCModOption* out) {
    if (package && !std::strcmp(package,lan_id)) {
        const auto& lan=static_cast<Profile*>(context)->lan;
        if (title_lan_karts && (index==0 || index==1)) {
            const bool count=index==0;
            copy(out->id,count ? "gamecubes" : "coop");
            copy(out->label,count ? "GameCubes" : "Co-op");
            copy(out->default_value,count ? "2" : "0");
            copy(out->value,std::to_string(count ? lan.count : int(lan.coop)));
            copy(out->description,count ? lan.guide() :
                "One controller per driver or two per kart. The game starts with this Co-op setting on every screen.");
            out->type=RECOMP_MOD_OPTION_CHOICE;
            // Keep higher, explicitly saved counts usable without advertising
            // them. A saved custom layout can always return to the public one.
            out->choice_count=count ? LanLayout::offered-1 : 2;
            out->disabled=count && LanLayout::offered==2 && lan.count==2;
            return 1;
        }
        if (title_lan_karts) index-=2;
        if(index<0 || index>=2*lan.count) return 0;
        const auto& choices=output_choices(index);
        const auto& key=static_cast<Profile*>(context)->outputs[index];
        copy(out->id,output_id(index));
        copy(out->label,"GameCube "+std::to_string(index/2+1)+(index%2 ? " monitor" : " audio"));
        copy(out->default_value,"default");
        const bool available=std::any_of(choices.begin(),choices.end(),[&](const auto& d){return d.key==key;});
        copy(out->value,available ? key : "default");
        if(!available) copy(out->description,"Saved device unavailable. Using the default until it reconnects.");
        out->type=RECOMP_MOD_OPTION_CHOICE;
        out->choice_count=int(choices.size());
        return 1;
    }
    if (is_mouse_mod(package)) {
        if (index < 0 || index >= mouse_action_count + 2)
            return 0;
        const auto& settings = static_cast<Profile*>(context)->keyboard_mouse;
        if (index >= 2) {
            const auto& action = mouse_actions()[index - 2];
            copy(out->id, action.id);
            copy(out->label, action.label);
            copy(out->group, action.group);
            copy(out->value, mk::encode_bindings(settings.bindings[index - 2]));
            copy(out->default_value, mk::encode_bindings(action.initial));
            out->type = RECOMP_MOD_OPTION_BINDING;
        } else if (index == 0) {
            copy(out->id, "sensitivity");
            copy(out->label, "Aim sensitivity");
            copy(out->group, "Mouse aim");
            copy(out->value, std::to_string(settings.sensitivity));
            copy(out->default_value, std::to_string(title_mouse_sensitivity));
            out->type = RECOMP_MOD_OPTION_INTEGER;
            out->min_value = mk::min_sensitivity;
            out->max_value = mk::max_sensitivity;
            out->step = 1;
        } else {
            copy(out->id, "invert-y");
            copy(out->label, "Invert vertical aim");
            copy(out->group, "Mouse aim");
            copy(out->value, settings.invert_y ? "true" : "false");
            copy(out->default_value, "false");
            out->type = RECOMP_MOD_OPTION_BOOLEAN;
        }
        return 1;
    }
    const auto* spec = option_for(package);
    if (GCNLLR_TITLE_NETPLAY && !handheld_ports && index == 1 && spec == &widescreen_option)
        spec = &multiplayer_aspect_option;
    else if (index != 0)
        return 0;
    if (!spec)
        return 0;
    copy(out->id, spec->id);
    copy(out->label, spec->label);
    copy(out->description, spec->description);
    copy(out->value, spec->selected(static_cast<Profile*>(context)->*spec->value).token);
    copy(out->default_value, spec->selected(spec->default_value).token);
    out->type = RECOMP_MOD_OPTION_CHOICE;
    out->choice_count = static_cast<int>(spec->count);
    return 1;
}

int mod_choice(void*, const char* package, const char* option, int index,
               RecompLauncherCModChoice* out) {
    if (package && !std::strcmp(package,lan_id)) {
        if (title_lan_karts && option && (!std::strcmp(option,"gamecubes") || !std::strcmp(option,"coop"))) {
            const bool count=!std::strcmp(option,"gamecubes");
            if(index<0 || index>=(count ? LanLayout::offered-1 : 2)) return 0;
            const auto value=std::to_string(index+(count ? 2 : 0));
            copy(out->value,value);
            copy(out->label,count ? value : index ? "On (two per kart)" : "Off (one per kart)");
            return 1;
        }
        const int i=output_index(option);
        if(i<0 || index<0 || size_t(index)>=output_choices(i).size()) return 0;
        const auto& choice=output_choices(i)[index];
        copy(out->value,choice.key);
        copy(out->label,choice.label);
        return 1;
    }
    const auto* spec = option_for(package, option);
    if (!spec || !option || std::strcmp(option, spec->id) ||
        index < 0 || static_cast<size_t>(index) >= spec->count)
        return 0;
    copy(out->value, spec->choices[index].token);
    copy(out->label, spec->choices[index].label);
    return 1;
}

int set_mod_option(void* context, const char* package, const char* option, const char* value) {
    if(package && !std::strcmp(package,lan_id)) {
        if(!option || !value) return 0;
        auto& profile=*static_cast<Profile*>(context);
        Profile proposed=profile;
        if(title_lan_karts && !std::strcmp(option,"gamecubes")) {
            if(std::strlen(value)!=1 || *value<'2' || *value>'0'+LanLayout::offered) return 0;
            proposed.lan.count=*value-'0';
        } else if(title_lan_karts && !std::strcmp(option,"coop")) {
            if(std::strcmp(value,"0") && std::strcmp(value,"1")) return 0;
            proposed.lan.coop=*value=='1';
        } else {
            const int i=output_index(option);
            if(i<0) return 0;
            const auto& choices=output_choices(i);
            if(std::none_of(choices.begin(),choices.end(),[&](const auto& d){return d.key==value;})) return 0;
            proposed.outputs[i]=value;
        }
        if(!proposed.save()) return 0;
        profile=std::move(proposed);
        return 1;
    }
    if (is_mouse_mod(package) && option && value) {
        auto& profile = *static_cast<Profile*>(context);
        Profile proposed = profile;
        auto& settings = proposed.keyboard_mouse;
        const std::string_view id(option), token(value);
        if (id == "sensitivity") {
            const char* end = token.data() + token.size();
            int percent;
            const auto parsed = std::from_chars(token.data(), end, percent);
            if (parsed.ec != std::errc{} || parsed.ptr != end ||
                !mk::save_sensitivity(profile.sensitivity_path(), percent))
                return 0;
            profile.keyboard_mouse.sensitivity = percent;
            return 1;
        } else if (id == "invert-y") {
            if (token != "true" && token != "false")
                return 0;
            settings.invert_y = token == "true";
        } else {
            const auto first = mouse_actions().begin();
            const auto end = first + mouse_action_count;
            const auto action = std::find_if(first, end,
                [=](const mk::ActionInfo& item) { return id == item.id; });
            if (action == end ||
                !mk::parse_bindings(token, settings.bindings[action - first]))
                return 0;
        }
        if (!proposed.save())
            return 0;
        profile = std::move(proposed);
        return 1;
    }
    const auto* spec = option_for(package, option);
    if (!spec || !option || !value || std::strcmp(option, spec->id))
        return 0;
    const auto end = spec->choices + spec->count;
    const auto choice = std::find_if(spec->choices, end, [=](const Choice& choice) {
        return std::strcmp(value, choice.token) == 0;
    });
    if (choice == end)
        return 0;
    auto& profile = *static_cast<Profile*>(context);
    Profile proposed = profile;
    proposed.*spec->value = choice->value;
    if (!proposed.save())
        return 0;
    profile = std::move(proposed);
    return 1;
}

int set_mod(void* context, const char* package, int enabled) {
    if (!package)
        return 0;
    auto& profile = *static_cast<Profile*>(context);
    for (int i = 0; i < mod_count(context); ++i) {
        const auto& mod = mods_catalog[i];
        if (std::strcmp(package, mod.id))
            continue;
        Profile proposed = profile;
        if (mod.enabled)
            proposed.*mod.enabled = enabled != 0;
        else if (enabled)
            proposed.enabled_title_mods.insert(mod.id);
        else
            proposed.enabled_title_mods.erase(mod.id);
        if (!proposed.save())
            return 0;
        profile = std::move(proposed);
        return 1;
    }
    return 0;
}

int set_feature(void* context, const char* package, const char* feature, int enabled) {
    return feature && package && !std::strcmp(feature, package) && set_mod(context, package, enabled);
}

int launch_game(const Profile& profile, bool background, const std::string& debug_port,
                const RecompLauncherCNetplayLaunch* match = nullptr) {
    if (reader_supported && profile.accessory_enabled) {
        if (profile.reader_rom.empty())
            throw std::runtime_error("Choose a U.S. e-Reader ROM on Player 2 or set Type to None.");
        const auto issue = reader_error(profile.reader_rom.c_str());
        if (!issue.empty()) throw std::runtime_error(issue);
    }
    const std::string bios = firmware_only ? profile.disc : profile.bios;
    int rate = profile.interpolation_rate;
    if (profile.interpolation && !rate) {
        // Resolve at Play so a saved display choice follows monitor changes.
        // recomp-ui releases its video reference on window close.
        rate = 60;
        if (SDL_InitSubSystem(SDL_INIT_VIDEO)) {
            const auto* mode = SDL_GetCurrentDisplayMode(SDL_GetPrimaryDisplay());
            if (mode && mode->refresh_rate > 0)
                rate = std::min(360, int(mode->refresh_rate + 0.5f));
            SDL_QuitSubSystem(SDL_INIT_VIDEO);
        }
    }
    const std::string interpolation_rate = std::to_string(profile.interpolation && rate > title_native_fps ? rate : 0);
    const auto local_ports = std::to_string(optional_handheld
        ? (profile.accessory_enabled ? 1u << (handheld_ports ? handheld_ports - 1 : 0) : 0u) : profile.local_handheld_mask);
    const auto base=fs::u8path(SDL_GetBasePath());
    const auto runner=(base/"engine/tools/title.py").u8string();
    const auto title=(base/"title.json").u8string();
    const auto python_path=player_python(base);
    const char* python=python_path.c_str();
    if (python_path!="python3" && !fs::is_regular_file(fs::u8path(python_path)))
        throw std::runtime_error("The application is incomplete. Extract a fresh copy before playing.");
    const auto bootstrap=(base/"engine/tools/player_python.py").u8string();
    std::vector<const char*> arguments{python, "-I", "-B", bootstrap.c_str(), runner.c_str(), "--title",title.c_str(),"play", "--work-root", runtime_directory.c_str(),
        "--profile", profile.directory.c_str(), "--port", debug_port.c_str()};
    if (ipl_sha256[0]) {
        arguments.push_back("--bios");arguments.push_back(bios.c_str());
    }
    if (!firmware_only) {
        arguments.push_back("--disc");arguments.push_back(profile.disc.c_str());
    }
    if (!profile.diagnostics)
        arguments.push_back("--no-diagnostics");
    for (const auto& id : profile.enabled_title_mods) {
        arguments.push_back("--title-mod");
        arguments.push_back(id.c_str());
    }
    if (!widescreen_supported || !profile.widescreen) {
        arguments.push_back("--no-fit-to-screen");
    } else {
        arguments.push_back("--widescreen-aspect");
        arguments.push_back(widescreen_option.selected(profile.widescreen_aspect).token);
    }
    if (handheld_widescreen_supported) {
        arguments.push_back("--handheld-aspect");
        arguments.push_back(profile.handheld_widescreen ?
            handheld_aspect_option.selected(profile.handheld_aspect).token : "off");
    }
    const auto scale = std::to_string(profile.supersampling ? profile.supersampling_scale : 1);
    if (handheld_ports) {
        if (game_cartridges) {
            static const char* numbers[]={"1","2","3","4"};
            for (unsigned i=0;i<profile.cartridges.size();++i) {
                const auto& slot=profile.cartridges[i];
                if (!slot.config.kind) continue;
                if (!slot.ready) throw std::runtime_error(slot.status);
                arguments.insert(arguments.end(),{"--gba-game",numbers[i],slot.config.image_path,slot.config.save_path});
            }
        } else if (optional_handheld) {
            arguments.push_back("--handheld-mask");
            arguments.push_back(local_ports.c_str());
        } else if (!match && solo_pad_supported) {
            if (profile.solo_pad) {
                arguments.push_back("--solo-pad");
            } else {
                arguments.push_back("--handheld-mask");
                arguments.push_back(local_ports.c_str());
            }
        }
        if (reader_supported && profile.accessory_enabled) {
            arguments.push_back("--gba-rom");
            arguments.push_back(profile.reader_rom.c_str());
        }
        arguments.push_back("--handheld-scale");
        arguments.push_back(!reader_supported && profile.handheld_supersampling ?
            handheld_scale_option.selected(profile.handheld_scale).token : "1");
        if (!reader_supported && profile.handheld_interpolation) arguments.push_back("--handheld-interpolation");
    }
    if (efb_supersampling) {
        arguments.push_back("--efb-scale");
        arguments.push_back(scale.c_str());
    }
    if (scanout_interpolation) {
        arguments.push_back("--interpolation-fps");
        arguments.push_back(interpolation_rate.c_str());
    }
    if (background)
        arguments.push_back("--background");
    std::string mouse_settings;
    if (keyboard_mouse_supported && profile.use_keyboard_mouse) {
        std::ostringstream encoded;
        profile.keyboard_mouse.write(encoded);
        mouse_settings = encoded.str();
        arguments.push_back("--keyboard-mouse");
        arguments.push_back(mouse_settings.c_str());
    }
    std::array<std::string, 4> match_values;
#if GCNLLR_TITLE_NETPLAY
    // Online rooms are carried over the lobby's ICE links, which this process
    // keeps and relays to the game over a private pipe pair.
    gcnllr::netplay_bridge::BridgePtr bridge;
    std::string pipe_input, pipe_output;
#endif
    if (match) {
        if (match->player_count < 2 || match->player_count > 4 || match->is_spectator ||
            match->host_spectates || match->rollback ||
            match->local_slot < 0 || match->local_slot >= match->player_count)
            throw std::runtime_error("This title requires a seated delay-sync match.");
#if GCNLLR_TITLE_NETPLAY
        // Either form rides the waiting room's ICE agents: the host hub, or the
        // two-player pair the server falls back to before a guest's path proof.
        const RNetLobbyJoinInfo* join = rnet_lobby_join_info();
        if (match->transport_ice_hub || (join && join->transport_ice_pair))
            bridge = gcnllr::netplay_bridge::open(*match, pipe_input, pipe_output);
#endif
        match_values[0] = std::to_string(match->session_id);
        match_values[1] = std::to_string(match->local_slot);
        match_values[2] = std::to_string(match->input_delay);
        for (int i = 0; i < match->player_count; ++i) {
            const int port = match->slot_port_valid ? match->slot_port[i] : i;
            if (port < 0 || port > 3)
                throw std::runtime_error("The match contains an invalid GameCube controller seat.");
            match_values[3].push_back(static_cast<char>('0' + port));
        }
        arguments.push_back("--netplay");
        for (const auto& value : match_values)
            arguments.push_back(value.c_str());
#if GCNLLR_TITLE_NETPLAY
        if (bridge) {
            // No socket in the game: the endpoints are unused placeholders.
            arguments.push_back("-");
            arguments.push_back("-");
            arguments.push_back("--netplay-pipe");
            arguments.push_back(pipe_input.c_str());
            arguments.push_back(pipe_output.c_str());
        } else
#endif
        {
            arguments.push_back(match->bind_hostport);
            arguments.push_back(match->peer_hostport);
        }
        if (handheld_ports) {
            if (match->session_variant != 0 && match->session_variant != 1)
                throw std::runtime_error("Unknown handheld visibility setting.");
            arguments.push_back("--netplay-handhelds");
            arguments.push_back(match->session_variant ? "all" : "mine");
        } else {
            arguments.push_back("--netplay-aspect");
            arguments.push_back(multiplayer_aspect_option.selected(profile.multiplayer_aspect).token);
        }
    } else {
        arguments.push_back("--cards");
        for (size_t slot = 0; slot < profile.card_paths.size(); ++slot)
            arguments.push_back(profile.card_enabled[slot] ? profile.card_paths[slot].c_str() : "-");
    }
    arguments.push_back(nullptr);
    if(profile.local_lan()) {
        const auto set=[](const std::string& key,const std::string& value) {
            if(!SDL_SetEnvironmentVariable(SDL_GetEnvironment(),key.c_str(),value.c_str(),true))
                throw std::runtime_error(SDL_GetError());
        };
        set("GCNLLR_LAN_COUNT",std::to_string(profile.lan.count));
        set("GCNLLR_LAN_LAYOUT",std::to_string(int(profile.lan.coop))+std::to_string(profile.lan_views));
        for(int i=0;i<2*profile.lan.count;++i)
            set((i%2 ? "GCNLLR_DISPLAY_OUTPUT_" : "GCNLLR_AUDIO_OUTPUT_")+std::to_string(i/2+1),profile.outputs[i]);
    }
    SDL_Process* process = SDL_CreateProcess(arguments.data(), false);
    if (!process)
        throw std::runtime_error(SDL_GetError());
#if GCNLLR_TITLE_NETPLAY
    if (bridge) gcnllr::netplay_bridge::start(*bridge);
#endif
    int code = 1;
    bool exited;
#if GCNLLR_TITLE_NETPLAY
    if (match) {
        rnet_lobby_host_relay_release_port();
        while (!(exited = SDL_WaitProcess(process, false, &code))) {
            rnet_lobby_pump();
            SDL_Delay(10);
        }
        gcnllr::netplay_bridge::close(bridge);
    } else
#endif
        exited = SDL_WaitProcess(process, true, &code);
    std::ofstream(fs::u8path(profile.directory) / "process-result.log")
        << "waited=" << exited << " exit=" << code << " detail=" << SDL_GetError() << '\n';
    SDL_DestroyProcess(process);
    if (exited && code == 6) {
        std::ifstream log(fs::u8path(profile.directory) / "play-error.log");
        std::string reason;
        if (std::getline(log, reason) && !reason.empty())
            throw std::runtime_error(reason);
    }
    if (!exited || code != 0)
        throw std::runtime_error("The game could not start or exited with an error. See play-error.log in the profile directory.");
    return 0;
}

int run_launcher(int argc, char** argv, bool& background, std::string& profile_directory) {
    std::string initial_disc, initial_bios, debug_port = "0";
    // Headless online match (QA): host or join a named lobby and play it.
    std::string auto_role, auto_name, auto_lobby;
    runtime_directory=(fs::u8path(SDL_GetBasePath())/"runtime").u8string();
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        if (arg == "--background") {
            background = true;
            continue;
        }
        if (i + 1 >= argc)
            throw std::runtime_error("Missing launcher option value.");
        const char* value = argv[++i];
        if (arg == "--work-root") runtime_directory=absolute_host_path(value);
        else if (arg == "--profile") profile_directory = value;
        else if (arg == "--disc") initial_disc = value;
        else if (arg == "--bios") initial_bios = value;
        else if (arg == "--port") debug_port = value;
        else if (arg == "--netplay-auto-role") auto_role = value;
        else if (arg == "--netplay-auto-name") auto_name = value;
        else if (arg == "--netplay-auto-lobby") auto_lobby = value;
        else throw std::runtime_error("Unknown launcher option.");
    }
    if (profile_directory.empty()) {
        char* pref = SDL_GetPrefPath("Recomp", profile_name);
        if (!pref)
            throw std::runtime_error(SDL_GetError());
        profile_directory = pref;
        SDL_free(pref);
    }
    Profile profile;
    profile_directory = absolute_host_path(profile_directory);
    profile.directory = profile_directory;
    fs::create_directories(fs::u8path(profile.directory));
#if GCNLLR_TITLE_NETPLAY
    gcnllr::session_log::start(fs::u8path(profile.directory), title_name, netplay_version);
#else
    gcnllr::session_log::start(fs::u8path(profile.directory), title_name, "");
#endif
    profile.load();
    if (!initial_disc.empty()) profile.disc = absolute_host_path(initial_disc);
    if (!initial_bios.empty()) profile.bios = absolute_host_path(initial_bios);
    if (firmware_only && initial_disc.empty() && !initial_bios.empty()) profile.disc=profile.bios;
    if (profile.bios.size() >= sizeof(RecompLauncherCSettings{}.bios_path))
        throw std::runtime_error("The firmware path is too long.");

    RecompLauncherCModProvider mods{};
    mods.ctx = &profile;
    mods.package_count = mod_count;
    mods.package_get = mod_package;
    mods.set_enabled = set_mod;
    mods.option_get = mod_option;
    mods.choice_get = mod_choice;
    mods.set_option = set_mod_option;
    mods.feature_count = mod_count;
    mods.feature_get = mod_feature;
    mods.feature_enable = set_feature;
    mods.feature_option_get = [](void* context, const char* package, const char* feature,
                                 int index, RecompLauncherCModOption* out) {
        return package && feature && !std::strcmp(package, feature)
            ? mod_option(context, package, index, out) : 0;
    };
    mods.feature_choice_get = [](void* context, const char* package, const char* feature,
                                 const char* option, int index, RecompLauncherCModChoice* out) {
        return package && feature && !std::strcmp(package, feature)
            ? mod_choice(context, package, option, index, out) : 0;
    };
    mods.feature_set_option = [](void* context, const char* package, const char* feature,
                                 const char* option, const char* value) {
        return package && feature && !std::strcmp(package, feature)
            ? set_mod_option(context, package, option, value) : 0;
    };

    const std::string config = (fs::u8path(profile.directory) / "ui.ini").u8string();
    const std::string binds = (fs::u8path(profile.directory) / "keybinds.ini").u8string();
    RecompLauncherCGameInfo game{};
    game.name = title_name;
    game.platform = "NINTENDO GAMECUBE";
    game.theme = "gamecube";
    game.region = "USA";
    game.rom_noun = firmware_only ? "IPL" : "disc image";
    game.has_bios = !firmware_only && ipl_sha256[0];
    static const char* const ipl_patterns[]={"*.bin","*.rom"};
    if (firmware_only) {
        game.rom_patterns=ipl_patterns;game.num_rom_patterns=2;
        game.rom_filter_desc="Original GameCube IPL";
    } else {
        // The content decides the container; NKit files (*.nkit.iso, *.nkit.gcz) match too.
        static const char* const discs[]{"*.iso", "*.gcm", "*.ciso", "*.gcz", "*.cgz", "*.wia", "*.rvz"};
        game.rom_patterns=discs;
        game.num_rom_patterns=std::size(discs);
        game.rom_filter_desc="GameCube disc (ISO, GCM, CISO, GCZ, WIA, RVZ, NKit)";
    }
    game.bios_name = "GameCube IPL";
    const char* const bios_patterns[]{"*.bin"};
    game.bios_patterns = bios_patterns;
    game.num_bios_patterns = 1;
    game.bios_filter_desc = "GameCube IPL (ipl.bin)";
    game.disc_verify = verify_disc;
    if (!firmware_only) {
        disc_verification_cache = fs::u8path(profile.directory) / "disc-verification";
        fs::create_directories(disc_verification_cache);
        game.prepare_on_select = 1;
        game.prepare_with_cancel = prepare_selected_disc;
        game.prepare_busy_status = "Verifying disc\xE2\x80\xA6";
    }
    game.bios_verify = game.has_bios ? verify_bios : nullptr;
    game.host_persists_paths = 1;
    game.persist_setup = persist_setup;
    game.persist_setup_ctx = &profile;
    game.config_path = config.c_str();
    game.keybinds_path = binds.c_str();
    ReaderSettings reader{profile};
    game.num_players = title_players;
    if (has_lan) {
        game.native_player_count = title_lan_karts ? 16 : 8;
        game.local_player_context = &profile;
        game.local_player_limit = [](void* context) {
            const auto& host=*static_cast<Profile*>(context);
            return host.local_lan() ? host.lan.players() : 4;
        };
        game.local_port_label = [](void* context,int player,char* text,size_t size) {
            const auto& host=*static_cast<Profile*>(context);
            if(!host.local_lan()) return;
            const int ports=host.lan.ports();
            SDL_snprintf(text,size,"P%d  GC%d.%d",player+1,player/ports+1,player%ports+1);
        };
        game.local_port_help = [](void* context,unsigned connected,char* text,size_t size) {
            const auto& host=*static_cast<Profile*>(context);
            std::string message;
            if(host.local_lan()) host.lan.required(connected,&message);
            SDL_strlcpy(text,message.c_str(),size);
        };
        if (!background)
            game.missing_local_controller = [](void* context, unsigned connected) {
                auto& host=*static_cast<Profile*>(context);
                host.live_lan_ports=connected;
                return host.local_lan() ? host.lan.required(connected) : 0;
            };
    }
    game.lock_device = !controller_profiles;
    game.settings_bindings = controller_profiles;
    if (game_cartridges) {
        bind_cartridges(profile,game);
    } else if (reader_supported) {
        reader.bind(game);
    } else if (optional_handheld) {
        static constexpr unsigned bit = 1u << (title_players - 1);
        static constexpr RecompLauncherCControllerType types[] = {
            {0, bit - 1, 0, "GameCube", nullptr, nullptr},
            {0, bit, 0, "None", "Leave this port disconnected.", nullptr},
            {1, bit, 0, "Game Boy Advance",
             "Choose a keyboard or controller under Input. The screen opens when the game starts the link. Close it to disconnect.",
             "assets/img/pad_gba.tga"}
        };
        game.controller_types = types;
        game.controller_type_count = static_cast<int>(std::size(types));
    } else if (solo_pad_supported) {
        static constexpr RecompLauncherCControllerType types[] = {
            {0, (1u << handheld_ports) - 1u, 0, "GBA",
             "One GBA opens per connected input. Choose None on unused players.", "assets/img/pad_gba.tga"},
            {1, 1u, 1, "Gamecube",
             "Solo play only. No GBA windows open. Netplay always uses GBAs.", nullptr}
        };
        game.controller_types = types;
        game.controller_type_count = static_cast<int>(std::size(types));
    }
    game.mods = &mods;
    static const char* const card_patterns[]={"*.raw","*.gcp","*.gci"};
    static const RecompLauncherCCardPathSlot card_slots[]={
        {"Memory Card A","Choose a memory card",card_patterns,3,"GameCube memory card or GCI save"},
        {"Memory Card B","Choose a memory card",card_patterns,3,"GameCube memory card or GCI save"}};
    RecompLauncherCCardPaths card_provider{};
    card_provider.slots=card_slots;card_provider.slot_count=2;card_provider.enable_switch=1;
    card_provider.ctx=&profile;
    card_provider.import_file=[](void* user,int slot,const char* source,char* out,size_t size,char* error,size_t cap) {
        try {const auto& p=*static_cast<Profile*>(user);
            const auto imported=gcnllr::cards::import_file(fs::u8path(source),fs::u8path(p.directory),static_cast<unsigned>(slot)).u8string();
            if(imported.size()>=size)throw std::runtime_error("The imported memory-card path is too long.");
            SDL_strlcpy(out,imported.c_str(),size);return 0;}
        catch(const std::exception& e){SDL_strlcpy(error,e.what(),cap);return 1;}
    };
    card_provider.validate=[](void*,int slot,const char* path,char* error,size_t cap) {
        try {if(!path || !*path)throw std::runtime_error("Choose a memory card.");
            // A chosen card that does not exist yet is created blank rather than holding the launch.
            const auto card=fs::u8path(path);gcnllr::cards::ensure(card,static_cast<unsigned>(slot));
            gcnllr::cards::inspect(card);return 0;}
        catch(const std::exception& e){SDL_strlcpy(error,e.what(),cap);return 1;}
    };
    card_provider.create=[](void*,int slot,const char* path,char* error,size_t cap) {
        try {gcnllr::cards::create(fs::u8path(path),static_cast<unsigned>(slot));return 0;}
        catch(const std::exception& e){SDL_strlcpy(error,e.what(),cap);return 1;}
    };
    card_provider.inspect=[](void*,int,const char* path,RecompLauncherCCardInfo* info) {
        try {const auto use=gcnllr::cards::inspect(fs::u8path(path));
            info->valid=1;info->capacity=use.capacity;info->used=use.used;
            SDL_strlcpy(info->status,use.formatted?"Ready":"Unformatted card",sizeof info->status);return 0;}
        catch(const std::exception& e){info->valid=0;SDL_strlcpy(info->status,e.what(),sizeof info->status);return 0;}
    };
    game.card_paths=&card_provider;
#if GCNLLR_TITLE_NETPLAY
    RecompNetplayHostHooks netplay{};
    netplay.game_name = title_name;
    netplay.game_version = netplay_version;
    netplay.content_fingerprint = disc_sha256;
    netplay.default_lobby_name = title_name;
    netplay.platform = "gamecube";
    netplay.input_player = 0;
    netplay.netplay_max_players = handheld_ports ? handheld_ports : 4;
    netplay.lan_max_players = netplay.netplay_max_players;
    if (handheld_ports) {
        static const RecompNetplaySessionVariant screens[] = {{0, "Only my GBA"}, {1, "All GBAs"}};
        netplay.session_variant_title = "GBA screens";
        netplay.session_variants = screens;
        netplay.session_variant_count = std::size(screens);
        netplay.default_session_variant = 0;
    }
    netplay.netplay_delay_sync_from_players = 2;
    netplay.fill_match_caps = [](void*, const RecompLauncherCSettings*, RNetLobbyMatchCaps* caps) {
        caps->rollback = 0;
        caps->input_prediction = 0;
    };
    if (recomp_netplay_host_init(&netplay))
        throw std::runtime_error("Recomp Net could not initialize.");
    const struct LobbyLifetime {
        ~LobbyLifetime() { recomp_netplay_host_shutdown(); }
    } lobby_lifetime;
    // The lobby server carries every online room over ICE host relay; keep the
    // shared launcher's default so the host's own caps agree with the room's.
    RecompLauncherCNetplayCallbacks callbacks = *recomp_netplay_host_callbacks();
    callbacks.rollback_set = nullptr;
    callbacks.input_prediction_set = nullptr;
    callbacks.relay_via_ice_set = nullptr;
    game.netplay_supported = 1;
    game.netplay = &callbacks;
#endif

    RecompLauncherCSettings settings{};
    settings.window_scale = 2;
    settings.enable_audio = 1;
    settings.volume = 100;
    settings.audio_freq = 48000;
    copy(settings.bios_path, profile.bios);
    for (size_t slot = 0; slot < profile.card_paths.size(); ++slot) {
        if (profile.card_paths[slot].empty()) {
            const auto path = fs::u8path(profile.directory) / (slot == 0 ? "MemoryCardA.raw" : "MemoryCardB.raw");
            gcnllr::cards::ensure(path, static_cast<unsigned>(slot));
            profile.card_paths[slot] = path.u8string();
        } else {
            // A saved card path whose file is gone gets a blank card at that path. If that
            // fails (for example a drive that is no longer present), the card row shows why.
            try { gcnllr::cards::ensure(fs::u8path(profile.card_paths[slot]), static_cast<unsigned>(slot)); }
            catch (const std::exception&) {}
        }
        if (profile.card_paths[slot].size() >= sizeof(settings.memcard_path[slot]))
            throw std::runtime_error("The memory-card path is too long.");
        copy(settings.memcard_path[slot], profile.card_paths[slot]);
    }
    const char* base = SDL_GetBasePath();
    if (!base)
        throw std::runtime_error(SDL_GetError());
    const std::string assets = (fs::u8path(base) / "assets").u8string();
    char chosen[4096]{};
    // Shared UI fallbacks also use the process directory for preference files.
    fs::current_path(fs::u8path(profile.directory));
    // Headless online match (QA). After the move into the profile: the lobby
    // sign-in is read from there.
    if (!auto_role.empty()) {
#if GCNLLR_TITLE_NETPLAY
        if (auto_lobby.empty() || (auto_role != "host" && auto_role != "guest"))
            throw std::runtime_error("--netplay-auto-role host|guest needs --netplay-auto-lobby NAME.");
        RecompLauncherCNetplayLaunch launch{};
        if (recomp_netplay_host_auto_launch(auto_role.c_str(), auto_name.c_str(), auto_lobby.c_str(),
                                            180000u, &launch) != 0)
            throw std::runtime_error("The headless online match did not start.");
        return launch_game(profile, background, debug_port, &launch);
#else
        throw std::runtime_error("This title was built without netplay.");
#endif
    }
    constexpr int reader_port = reader_supported ? int(handheld_ports) - 1 : -1;
    auto initial_pads = gcnllr::gamecube_input::defaults();
    if constexpr (reader_supported) initial_pads[reader_port] = gcnllr::reader::defaults();
    auto pads = initial_pads;
    // Keep saved bindings indexed by player even when the console split changes.
    // The first two banks retain the original eight-player file locations.
    std::array<gcnllr::gamecube_input::Profile,4> banks;
    const auto cube_dir=[](int cube) {
        return cube ? fs::path("GameCube"+std::to_string(cube+1)) : fs::path(".");
    };
    RecompLauncherCSettings defaults = settings;
    if (optional_handheld && !reader_supported) settings.pad_mode[title_players - 1] = profile.accessory_enabled ? 1 : 0;
    if (solo_pad_supported) settings.pad_mode[0] = profile.solo_pad ? 1 : 0;
    if (controller_profiles) {
        if (!SDL_InitSubSystem(SDL_INIT_GAMEPAD))
            throw std::runtime_error(SDL_GetError());
        // Keep SDL instance IDs valid until we consume the shared picker's result.
        recomp_launcher_set_preserve_sdl(1);
        if (fs::exists("controllers.cfg") && !gcnllr::gamecube_input::load("controllers.cfg", pads))
            throw std::runtime_error("The controller settings could not be read.");
        if constexpr (reader_supported) {
            if (!profile.reader_controls_saved && pads[reader_port].sources == RI_SOURCE_NONE)
                pads[reader_port] = initial_pads[reader_port];
        }
        gcnllr::controllers::read(defaults, initial_pads, {}, reader_port);
        gcnllr::controllers::read(settings, pads, gcnllr::gamecube_input::connected_devices(), reader_port);
        if (has_lan) {
            const auto devices = gcnllr::gamecube_input::connected_devices();
            for(int i=1;i<game.native_player_count/4;++i) {
                const auto path=cube_dir(i)/"controllers.cfg";
                banks[i]=gcnllr::gamecube_input::unassigned_profile();
                gcnllr::controllers::read(defaults,banks[i],{},-1,4*i);
                if(fs::exists(path) && !gcnllr::gamecube_input::load(path,banks[i]))
                    throw std::runtime_error("The LAN controller settings could not be read.");
                gcnllr::controllers::read(settings,banks[i],devices,-1,4*i);
            }
        }
        game.default_settings = &defaults;
    }
    recomp_launcher_set_window_hidden(background);
    while (true) {
        settings.netplay_launch = {};
        for (size_t slot = 0; slot < profile.card_enabled.size(); ++slot)
            settings.memcard_enabled[slot] = profile.card_enabled[slot] ? 1 : -1;
        gcnllr::cards::begin_ui();
        const int result = recomp_launcher_run_window(title_name, &settings, &game, assets.c_str(),
                                                       profile.disc.c_str(), chosen, sizeof(chosen));
        if (controller_profiles &&
            (result == RECOMP_LAUNCHER_RESULT_QUIT || result == RECOMP_LAUNCHER_RESULT_LAUNCH)) {
            if (optional_handheld && !reader_supported) profile.accessory_enabled = settings.pad_mode[title_players - 1] == 1;
            if (solo_pad_supported) profile.solo_pad = settings.pad_mode[0] == 1;
            const auto devices = gcnllr::gamecube_input::connected_devices();
            gcnllr::controllers::apply(pads, settings, devices, reader_port);
            if (has_lan) {
                banks[0]=pads;
                for(int i=1;i<game.native_player_count/4;++i) {
                    gcnllr::controllers::apply(banks[i],settings,devices,-1,4*i);
                    fs::create_directories(cube_dir(i));
                    if(!gcnllr::gamecube_input::save(cube_dir(i)/"controllers.cfg",banks[i]))
                        throw std::runtime_error("The LAN controller settings could not be saved.");
                }
                if(profile.local_lan() && result==RECOMP_LAUNCHER_RESULT_LAUNCH) {
                    profile.lan_views=1;
                    const int ports=profile.lan.ports();
                    for(int i=0;i<profile.lan.count;++i) {
                        auto local=gcnllr::gamecube_input::unassigned_profile();
                        for(int p=0;p<ports;++p) {
                            const int player=i*ports+p;
                            // Freeze the same deduplicated live seats that admitted Play.
                            // Preserve disconnected bindings in the saved banks only.
                            if(!background && !(profile.live_lan_ports & (1u << player))) continue;
                            local[p]=banks[player/4][player%4];
                            if(local[p].sources!=RI_SOURCE_NONE)
                                profile.lan_views=std::max(profile.lan_views,1+p/(profile.lan.coop ? 2 : 1));
                        }
                        fs::create_directories(cube_dir(i));
                        if(!gcnllr::gamecube_input::save(cube_dir(i)/"lan-controllers.cfg",local))
                            throw std::runtime_error("The GameCube port assignments could not be saved.");
                    }
                    if(profile.lan_views==3) profile.lan_views=4;
                }
            }
            profile.reader_controls_saved = reader_supported;
            if (solo_pad_supported) {
                // Freeze local cabling at launch. Reconnecting the same pad during
                // play must not reset a handheld or change the recorded topology.
                profile.local_handheld_mask = 0;
                for (int i = 0; i < handheld_ports; ++i) {
                    const auto key = gcnllr::gamecube_input::device_key(pads[i]);
                    if (key == "keyboard" || std::any_of(devices.begin(), devices.end(),
                            [&](const auto& d) { return key == gcnllr::gamecube_input::device_key(d); }))
                        profile.local_handheld_mask |= 1u << i;
                }
            }
            if (!gcnllr::gamecube_input::save("controllers.cfg", pads))
                throw std::runtime_error("The controller settings could not be saved.");
        }
        if (result == RECOMP_LAUNCHER_RESULT_QUIT || result == RECOMP_LAUNCHER_RESULT_LAUNCH) {
            for (size_t slot = 0; slot < profile.card_paths.size(); ++slot) {
                profile.card_paths[slot] = settings.memcard_path[slot];
                profile.card_enabled[slot] = settings.memcard_enabled[slot] > 0;
            }
        }
        if (result == RECOMP_LAUNCHER_RESULT_QUIT) {
            if (!profile.save())
                throw std::runtime_error("The launcher profile could not be saved.");
            return 0;
        }
        if (result != RECOMP_LAUNCHER_RESULT_LAUNCH)
            throw std::runtime_error("The shared launcher could not open.");
        if (persist_setup(&profile, chosen, settings.bios_path) != 0)
            throw std::runtime_error("The launcher profile could not be saved.");
#if GCNLLR_TITLE_NETPLAY
        if (settings.netplay_launch.enabled) {
            try {
                launch_game(profile, background, debug_port, &settings.netplay_launch);
            } catch (const std::exception& error) {
                std::ofstream(fs::u8path(profile.directory) / "launcher-error.log") << error.what() << '\n';
                recomp_netplay_host_set_runtime_error(error.what());
            }
            recomp_netplay_host_begin_soft_return(&game, 1);
            profile.refresh_sensitivity();
            continue;
        }
#endif
        return launch_game(profile, background, debug_port);
    }
}
}  // namespace

int main(int argc, char** argv) {
    bool background = false;
    std::string directory;
    int result = 1;
    try {
        result = run_launcher(argc, argv, background, directory);
    } catch (const std::exception& error) {
        std::fprintf(stderr, "launcher error: %s\n", error.what());
        if (!directory.empty())
            std::ofstream(fs::u8path(directory) / "launcher-error.log") << error.what() << '\n';
        if (!background)
            SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title_name, error.what(), nullptr);
    }
    gcnllr::session_log::stop();
    return result;
}

#ifdef _WIN32
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    return SDL_RunApp(0, nullptr, main, nullptr);
}
#endif
