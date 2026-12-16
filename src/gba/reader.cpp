// SPDX-License-Identifier: MIT
#include <SDL3/SDL.h>
#include "reader_controls.hpp"
#include <cstdlib>
#include <cstring>
#include <string>
#include <mutex>
#include <cstdio>

namespace {
std::mutex lock;
bool waiting{};
std::string selected;
void SDLCALL picked(void*, const char* const* paths, int) {
    std::lock_guard guard(lock);
    selected=paths && paths[0] ? paths[0] : "";
    waiting=false;
}
}

// Local keyboard scans come from the SDL window that owns focus. Physical
// controllers still arrive through the regular per-field hardware samples.
extern "C" bool gcn_reader_input(unsigned port, int* keys) {
    auto bindings=gcnllr::reader::defaults();
    if (const char* file=std::getenv("GCNLLR_CONTROLLER_PROFILE"); file && *file) {
        gcnllr::gamecube_input::Profile profile;
        if (!gcnllr::gamecube_input::load(std::filesystem::u8path(file),profile) || port>=profile.size())
            return false;
        bindings=profile[port];
    }
    if (bindings.device=="keyboard") {
        for (size_t i=0;i<gcnllr::reader::controls.size();++i)
            keys[i]=bindings.keyboard[gcnllr::reader::controls[i]].code;
    }
    return !bindings.device.empty() && bindings.device!="keyboard";
}

extern "C" int gcn_reader_load(const char* path,uint8_t* bytes,unsigned capacity,
                               char* file,unsigned size,char* error,unsigned limit) {
    std::string name;
    if (path && !*path) {
        static const SDL_DialogFileFilter filters[]={{"One e-Reader card","raw;zip"}};
        {
            std::lock_guard guard(lock);
            waiting=true;
        }
        SDL_ShowOpenFileDialog(picked,nullptr,nullptr,filters,1,nullptr,false);
        return -2;
    }
    if (!path) {
        std::lock_guard guard(lock);
        if (waiting) return -2;
        if (selected.empty()) return 0;
        name=selected;
        path=name.c_str();
    }
    const auto python=std::getenv("GCNLLR_READER_PYTHON");
    const auto tool=std::getenv("GCNLLR_READER_TOOL");
    if (!python || !tool || std::strlen(path)>=size) return -1;
    const char* args[]={python,"-I","-B",tool,"card",path,nullptr};
    auto process=SDL_CreateProcess(args,true);
    if (!process) return -1;
    size_t length=0;
    int code=1;
    auto data=static_cast<char*>(SDL_ReadProcess(process,&length,&code));
    int count=-1;
    if (data && !code && length && length<=capacity) {
        std::memcpy(bytes,data,length);
        std::snprintf(file,size,"%s",path);
        // Remember a successful picker result only. Cancellation and invalid
        // cards leave the previous selection intact.
        if (!name.empty()) {
            if (const char* storage=std::getenv("GCNLLR_READER_CARD_FILE")) {
                const auto pending=std::string(storage)+".tmp";
                if (SDL_SaveFile(pending.c_str(),name.data(),name.size()) &&
                    !SDL_RenamePath(pending.c_str(),storage))
                    SDL_RemovePath(pending.c_str());
            }
        }
        count=int(length);
    } else if (data && code && length<limit) {
        std::snprintf(error,limit,"%.*s",int(length),data);
    }
    SDL_free(data);
    SDL_DestroyProcess(process);
    return count;
}
