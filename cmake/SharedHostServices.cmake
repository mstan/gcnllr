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
    set(units "src/atomic_file.c")
  elseif(name STREQUAL "diagnostics")
    # The development transport and the production session recorder: the
    # bounded background replay writer and its C facade (beads-dvy.1.57).
    set(units "src/diagnostics_server.c" "src/replay_writer.cpp" "src/replay_c.cpp")
  else()
    message(FATAL_ERROR "Unknown shared host-service profile: ${name}")
  endif()
  set(sources "")
  foreach(unit IN LISTS units)
    if(NOT EXISTS "${source}/${unit}")
      message(FATAL_ERROR "Initialize the pinned recomp-${name}-core submodule recursively")
    endif()
    list(APPEND sources "${source}/${unit}")
  endforeach()
  add_library(recomp_${name}_core STATIC ${sources})
  add_library(recomp-${name}-core::core ALIAS recomp_${name}_core)
  target_include_directories(recomp_${name}_core PUBLIC "${source}/include")
  target_compile_features(recomp_${name}_core PUBLIC c_std_11)
  set_target_properties(recomp_${name}_core PROPERTIES POSITION_INDEPENDENT_CODE ON)
  if(name STREQUAL "diagnostics")
    find_package(Threads REQUIRED)
    target_compile_features(recomp_${name}_core PUBLIC cxx_std_17 PRIVATE cxx_std_20)
    target_link_libraries(recomp_${name}_core PUBLIC Threads::Threads)
    if(WIN32)
      target_link_libraries(recomp_${name}_core PUBLIC ws2_32)
    endif()
  endif()
endfunction()
