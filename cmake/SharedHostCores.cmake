# SPDX-License-Identifier: MIT
# Pinned RetroPortingToolKit host cores for the native GameCube host:
# controller policy (recomp-input-core) and presentation geometry, pacing and
# PNG capture (recomp-presentation-core). Add them while project() is active;
# the deferred machine and native GX attachments only consume the targets.
include_guard(GLOBAL)
get_filename_component(_gcnllr_host_cores "../external/shared-cores" ABSOLUTE
  BASE_DIR "${CMAKE_CURRENT_LIST_DIR}")
foreach(_core IN ITEMS recomp-input-core recomp-presentation-core)
  if(NOT EXISTS "${_gcnllr_host_cores}/${_core}/CMakeLists.txt")
    message(FATAL_ERROR "Initialize the pinned ${_core} submodule recursively")
  endif()
endforeach()
if(NOT TARGET recomp-input::core)
  set(RECOMP_INPUT_BUILD_TESTS OFF CACHE BOOL "Standalone input tests" FORCE)
  add_subdirectory("${_gcnllr_host_cores}/recomp-input-core" "${CMAKE_BINARY_DIR}/shared-input"
    EXCLUDE_FROM_ALL)
endif()
if(NOT TARGET retro-runtime::presentation)
  add_subdirectory("${_gcnllr_host_cores}/recomp-presentation-core"
    "${CMAKE_BINARY_DIR}/shared-presentation" EXCLUDE_FROM_ALL)
endif()
set_target_properties(recomp_input_core retro_presentation PROPERTIES POSITION_INDEPENDENT_CODE ON)
