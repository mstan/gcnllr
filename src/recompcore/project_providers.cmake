# SPDX-License-Identifier: MIT
if(GCNLLR_RECOMP_NETPLAY)
  include("${CMAKE_CURRENT_LIST_DIR}/../../cmake/RecompNet.cmake")
endif()
# add_subdirectory is forbidden during the deferred machine attachment. Only
# the dependency belongs here; its Aurora backend waits for SDL/Aurora targets.
if(NOT TARGET recomp-audio::core)
  set(RECOMP_AUDIO_BUILD_TESTS OFF CACHE BOOL "Standalone audio tests" FORCE)
  add_subdirectory("${CMAKE_CURRENT_LIST_DIR}/../../external/shared-cores/recomp-audio-core"
    "${CMAKE_BINARY_DIR}/shared-audio" EXCLUDE_FROM_ALL)
endif()
