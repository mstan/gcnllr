# SPDX-License-Identifier: MIT
set(GCNLLR_RECOMP_NET_ROOT "" CACHE PATH "Offline Recomp Net checkout with startup profile negotiation")

function(gcnllr_add_recomp_net)
  if(TARGET recomp_net::recomp_net)
    return()
  endif()
  set(RNET_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(RNET_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  # The lobby server carries every online match over ICE. A netplay build
  # without it shows online play and can never start a match, so it is not
  # a choice: on, with libjuice bundled, and checked below.
  set(RNET_ENABLE_ICE ON CACHE BOOL "" FORCE)
  set(RNET_ICE_BUNDLE_STATIC ON CACHE BOOL "" FORCE)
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
  # libjuice logs with __FILE__: without a prefix map every player executable
  # carries this machine's build directory, which release packaging refuses.
  if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
    foreach(_rnet_target IN ITEMS juice-static juice recomp_net)
      if(TARGET ${_rnet_target})
        get_target_property(_rnet_source ${_rnet_target} SOURCE_DIR)
        target_compile_options(${_rnet_target} PRIVATE "-ffile-prefix-map=${_rnet_source}=${_rnet_target}")
      endif()
    endforeach()
  endif()
  get_target_property(_rnet_definitions recomp_net INTERFACE_COMPILE_DEFINITIONS)
  if(NOT RNET_ENABLE_ICE OR NOT "RNET_ENABLE_ICE=1" IN_LIST _rnet_definitions)
    message(FATAL_ERROR "Netplay titles require Recomp Net with ICE (RNET_ENABLE_ICE)")
  endif()
endfunction()

if(GCNLLR_RECOMP_NETPLAY AND CMAKE_PROJECT_NAME STREQUAL "bluewake_windows")
  gcnllr_add_recomp_net()
endif()
