# SPDX-License-Identifier: MIT
get_filename_component(_gcn_engine "../.." ABSOLUTE BASE_DIR "${CMAKE_CURRENT_LIST_DIR}")
include("${_gcn_engine}/cmake/SharedHostServices.cmake")
gcnllr_add_shared_host_service(persistence)
gcnllr_add_shared_host_service(diagnostics)
if(NOT TARGET recomp-audio::core)
  set(RECOMP_AUDIO_BUILD_TESTS OFF CACHE BOOL "Standalone audio tests" FORCE)
  add_subdirectory("${_gcn_engine}/external/shared-cores/recomp-audio-core"
    "${CMAKE_BINARY_DIR}/shared-audio" EXCLUDE_FROM_ALL)
endif()
if(GCNLLR_RECOMP_NETPLAY)
  include("${_gcn_engine}/cmake/RecompNet.cmake")
endif()
