# SPDX-License-Identifier: MIT
include_guard(GLOBAL)
get_filename_component(_gcnllr_shared_default "../external/shared-cores" ABSOLUTE
  BASE_DIR "${CMAKE_CURRENT_LIST_DIR}")
set(RECOMP_SHARED_CORE_ROOT "${_gcnllr_shared_default}" CACHE PATH
  "Pinned shared host-service sources")

# The BlueWake composition attaches its machine after declaring donor targets.
# CMake forbids add_subdirectory during that deferred call. Compile only the
# provider profiles used by this consumer, directly from the pinned sources;
# persistence envelopes/workers and diagnostics replay remain independent.
function(gcnllr_add_shared_host_service name)
  if(TARGET recomp_${name}_core)
    return()
  endif()
  set(source "${RECOMP_SHARED_CORE_ROOT}/recomp-${name}-core")
  if(name STREQUAL "persistence")
    set(unit "src/atomic_file.c")
  elseif(name STREQUAL "diagnostics")
    set(unit "src/diagnostics_server.c")
  else()
    message(FATAL_ERROR "Unknown shared host-service profile: ${name}")
  endif()
  if(NOT EXISTS "${source}/${unit}")
    message(FATAL_ERROR "Initialize the pinned recomp-${name}-core submodule recursively")
  endif()
  add_library(recomp_${name}_core STATIC "${source}/${unit}")
  add_library(recomp-${name}-core::core ALIAS recomp_${name}_core)
  target_include_directories(recomp_${name}_core PUBLIC "${source}/include")
  target_compile_features(recomp_${name}_core PUBLIC c_std_11)
  set_target_properties(recomp_${name}_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
  if(WIN32 AND name STREQUAL "diagnostics")
    target_link_libraries(recomp_${name}_core PUBLIC ws2_32)
  endif()
endfunction()
