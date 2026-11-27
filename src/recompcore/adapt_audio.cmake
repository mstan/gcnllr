# SPDX-License-Identifier: MIT
# Compatibility entry point; guarded adaptation and device ownership are shared.
set(_audio_core "${GCNLLR_ROOT}/external/shared-cores/recomp-audio-core")
if(NOT TARGET recomp-audio::core)
  set(RECOMP_AUDIO_BUILD_TESTS OFF CACHE BOOL "Standalone audio tests" FORCE)
  add_subdirectory("${_audio_core}" "${CMAKE_BINARY_DIR}/shared-audio" EXCLUDE_FROM_ALL)
endif()
include("${_audio_core}/backends/aurora/provider.cmake")
set(_audio_rollback)
if(GCNLLR_GAME_STATE AND GCNLLR_RECOMP_NETPLAY AND NOT GCNLLR_FUNCTION_NATIVE_SOURCES)
  set(_audio_rollback ROLLBACK)
endif()
recomp_audio_add_aurora_backend("${_gxr}" ${_audio_rollback})
get_target_property(GCNLLR_ADAPTED_AUDIO recomp_audio_aurora_gpl RECOMP_AUDIO_ADAPTED_SOURCE)
