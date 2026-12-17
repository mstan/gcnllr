# SPDX-License-Identifier: MIT
# Compatibility entry point; guarded adaptation and device ownership are shared.
set(_audio_core "${GCNLLR_ROOT}/external/shared-cores/recomp-audio-core")
if(NOT TARGET recomp-audio::core)
  set(RECOMP_AUDIO_BUILD_TESTS OFF CACHE BOOL "Standalone audio tests" FORCE)
  add_subdirectory("${_audio_core}" "${CMAKE_BINARY_DIR}/shared-audio" EXCLUDE_FROM_ALL)
endif()
include("${_audio_core}/backends/aurora/provider.cmake")
set(_audio_rollback)
if(GCNLLR_GAME_STATE AND GCNLLR_RECOMP_NETPLAY)
  set(_audio_rollback ROLLBACK)
endif()
recomp_audio_add_aurora_backend("${_gxr}" ${_audio_rollback})
get_target_property(GCNLLR_ADAPTED_AUDIO recomp_audio_aurora_gpl RECOMP_AUDIO_ADAPTED_SOURCE)
# Attach the shared audio provider's actual request/throttle boundaries to the
# engine's always-on bounded record. Compose a build-tree source, never alter
# the pinned shared provider's working tree or its audio behaviour.
set(_audio_session "${_audio_core}/backends/aurora/session.cpp")
file(READ "${_audio_session}" _audio_observed)
set(_audio_underrun "        underruns.fetch_add(1,std::memory_order_relaxed);")
set(_audio_throttle "        ++g_audio_throttle_count;")
set(_audio_delay "        SDL_DelayPrecise(uint64_t(queued - max_queued) * 1000000000ull / bytes_per_second);")
# Every anchor must occur exactly once; a moved or duplicated boundary fails
# configuration instead of silently dropping or duplicating a record.
foreach(_anchor IN ITEMS _audio_underrun _audio_throttle _audio_delay)
  string(FIND "${_audio_observed}" "${${_anchor}}" _first)
  string(FIND "${_audio_observed}" "${${_anchor}}" _last REVERSE)
  if(_first EQUAL -1 OR NOT _first EQUAL _last)
    message(FATAL_ERROR "Shared audio attribution boundary ${_anchor} is missing or repeated in ${_audio_session}")
  endif()
endforeach()
string(REPLACE "${_audio_underrun}"
  "${_audio_underrun}\n        const auto event_ns=gcn_hitch_now_ns();\n        gcn_hitch_record(GCN_HITCH_AUDIO_UNDERRUN,uint32_t(additional),0,event_ns,event_ns,0);"
  _audio_observed "${_audio_observed}")
string(REPLACE "${_audio_throttle}"
  "${_audio_throttle}\n        const auto throttle_begin=gcn_hitch_now_ns();"
  _audio_observed "${_audio_observed}")
string(REPLACE "${_audio_delay}"
  "${_audio_delay}\n        gcn_hitch_record(GCN_HITCH_AUDIO_THROTTLE,uint32_t(queued-max_queued),0,throttle_begin,gcn_hitch_now_ns(),0);"
  _audio_observed "${_audio_observed}")
string(REPLACE "    if (total>0) requested.fetch_add"
  "    static thread_local gcnllr::WorkerClocks::Member observation(audio_workers);\n    if (total>0) requested.fetch_add"
  _audio_observed "${_audio_observed}")
string(PREPEND _audio_observed "#include <gcnllr/hitch_ring.h>\n#include <gcnllr/worker_clock.hpp>\nstatic gcnllr::WorkerClocks audio_workers;\nextern \"C\" uint64_t gcn_native_audio_worker_ns(void){return audio_workers.ns();}\n")
set(_audio_observed_path "${CMAKE_CURRENT_BINARY_DIR}/audio_hitch_session.cpp")
file(CONFIGURE OUTPUT "${_audio_observed_path}" CONTENT "${_audio_observed}" @ONLY)
get_target_property(_audio_sources recomp_audio_aurora_gpl SOURCES)
# Route only the host output. PCM generation and timing stay identical.
file(READ "${GCNLLR_ADAPTED_AUDIO}" _device_source)
set(_open_default "SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK,")
string(FIND "${_device_source}" "${_open_default}" _open_index)
if(_open_index EQUAL -1)
  message(FATAL_ERROR "Missing shared audio output device selection point")
endif()
string(REPLACE "${_open_default}" "SDL_OpenAudioDeviceStream(gcnllr::outputs::playback(),"
       _device_source "${_device_source}")
string(PREPEND _device_source "#include \"gamecube_outputs.hpp\"\n")
set(_device_path "${CMAKE_CURRENT_BINARY_DIR}/audio_output.cpp")
file(CONFIGURE OUTPUT "${_device_path}" CONTENT "${_device_source}" @ONLY)
list(REMOVE_ITEM _audio_sources "${GCNLLR_ADAPTED_AUDIO}")
list(APPEND _audio_sources "${_device_path}")
set(GCNLLR_ADAPTED_AUDIO "${_device_path}")
target_include_directories(recomp_audio_aurora_gpl PRIVATE "${_floor}/native/gx")
list(REMOVE_ITEM _audio_sources "${_audio_session}")
list(APPEND _audio_sources "${_audio_observed_path}")
set_property(TARGET recomp_audio_aurora_gpl PROPERTY SOURCES "${_audio_sources}")
target_include_directories(recomp_audio_aurora_gpl PRIVATE "${_floor}/include")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_audio_session}")
