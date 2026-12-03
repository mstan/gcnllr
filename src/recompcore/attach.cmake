# SPDX-License-Identifier: MIT
# Attach our native machine and existing ordered-readback GX service to the
# pinned donor dependency build. Its title executable is not our entry point.
include("${CMAKE_CURRENT_LIST_DIR}/../native_services/attach.cmake")
# Dependencies need directories while project() is active; CMake forbids
# add_subdirectory during the deferred machine attachment below.
set(CMAKE_PROJECT_bluewake_windows_INCLUDE "${CMAKE_CURRENT_LIST_DIR}/project.cmake")
set(_gcnllr_recompcore_source "${CMAKE_CURRENT_LIST_DIR}")
cmake_language(DEFER CALL include "${_gcnllr_recompcore_source}/CMakeLists.txt")
