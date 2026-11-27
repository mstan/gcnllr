# SPDX-License-Identifier: MIT
set(GCNLLR_RECOMP_NET_ROOT "${CMAKE_CURRENT_LIST_DIR}/../third_party/recomp-net" CACHE PATH "Pinned experimental Recomp Net source")
if(NOT GCNLLR_RECOMP_NET_ROOT)
  set(GCNLLR_RECOMP_NET_ROOT "${CMAKE_CURRENT_LIST_DIR}/../third_party/recomp-net" CACHE PATH "Pinned experimental Recomp Net source" FORCE)
endif()

function(gcnllr_add_recomp_net)
  if(TARGET recomp_net::recomp_net)
    return()
  endif()
  set(RNET_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
  set(RNET_BUILD_TESTS OFF CACHE BOOL "" FORCE)
  if(NOT EXISTS "${GCNLLR_RECOMP_NET_ROOT}/include/recomp_net/local_rollback.h")
    message(FATAL_ERROR
      "Experimental netplay needs the pinned Recomp Net source. Run git submodule update --init third_party/recomp-net or set GCNLLR_RECOMP_NET_ROOT.")
  endif()
  add_subdirectory("${GCNLLR_RECOMP_NET_ROOT}" "${CMAKE_BINARY_DIR}/recomp-net")
endfunction()

if(GCNLLR_RECOMP_NETPLAY AND CMAKE_PROJECT_NAME STREQUAL "bluewake_windows")
  gcnllr_add_recomp_net()
endif()
