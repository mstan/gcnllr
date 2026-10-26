# SPDX-License-Identifier: MIT
# Attach our native machine and existing ordered-readback GX service to the
# pinned donor dependency build. Its title executable is not our entry point.
include("${CMAKE_CURRENT_LIST_DIR}/../native_services/attach.cmake")
set(_gcnllr_recompcore_source "${CMAKE_CURRENT_LIST_DIR}")
cmake_language(DEFER CALL include "${_gcnllr_recompcore_source}/CMakeLists.txt")
