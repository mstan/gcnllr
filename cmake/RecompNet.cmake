# SPDX-License-Identifier: MIT
set(GCNLLR_RECOMP_NET_ROOT "" CACHE PATH "Offline Recomp Net checkout with startup profile negotiation")

function(gcnllr_add_recomp_net)
  if(TARGET recomp_net::recomp_net)
    return()
  endif()
  set(RNET_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(RNET_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  if(GCNLLR_RECOMP_NET_ROOT)
    if(NOT EXISTS "${GCNLLR_RECOMP_NET_ROOT}/include/recomp_net/startup_profiles.h")
      message(FATAL_ERROR "GCNLLR_RECOMP_NET_ROOT must support startup profile negotiation")
    endif()
    add_subdirectory("${GCNLLR_RECOMP_NET_ROOT}" "${CMAKE_BINARY_DIR}/recomp-net")
  else()
    include(FetchContent)
    FetchContent_Declare(gcnllr_recomp_net
      GIT_REPOSITORY https://github.com/TechnicallyComputers/recomp-net.git
      GIT_TAG 1982ad0a085c9373d738f7e5d756e1ff2197f00c)
    FetchContent_MakeAvailable(gcnllr_recomp_net)
  endif()
endfunction()

if(GCNLLR_RECOMP_NETPLAY AND CMAKE_PROJECT_NAME STREQUAL "bluewake_windows")
  gcnllr_add_recomp_net()
endif()
