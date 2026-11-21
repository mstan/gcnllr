# SPDX-License-Identifier: MIT
# Attach our native machine and existing ordered-readback GX service to the
# pinned donor dependency build. Its title executable is not our entry point.
include("${CMAKE_CURRENT_LIST_DIR}/../native_services/attach.cmake")
if(GCNLLR_RECOMP_NETPLAY)
  # A dependency needs its directory while project() is active. The machine
  # attaches later, after the donor's renderer and runtime targets exist.
  set(CMAKE_PROJECT_bluewake_windows_INCLUDE "${CMAKE_CURRENT_LIST_DIR}/../../cmake/RecompNet.cmake")
endif()
set(_gcnllr_recompcore_source "${CMAKE_CURRENT_LIST_DIR}")
cmake_language(DEFER CALL include "${_gcnllr_recompcore_source}/CMakeLists.txt")
