# SPDX-License-Identifier: MIT
include("${GCNLLR_ROOT}/cmake/SharedHostServices.cmake")
set(GCNLLR_CORE_SOURCE_DIR "${GCNLLR_ROOT}/third_party/lle/runtime" CACHE PATH "Shared machine source")
gcnllr_add_shared_host_service(diagnostics)
# Only the development target links the shared review endpoint.
add_library(gcnllr_native_debug STATIC "${CMAKE_CURRENT_LIST_DIR}/debug.cpp"
  "${RECOMP_SHARED_CORE_ROOT}/recomp-diagnostics-core/src/review_server.cpp"
  "${RECOMP_SHARED_CORE_ROOT}/recomp-diagnostics-core/src/review_png.cpp")
target_compile_definitions(gcnllr_native_debug PRIVATE RECOMP_DIAGNOSTICS_REVIEW_DEV=1)
target_compile_features(gcnllr_native_debug PRIVATE cxx_std_20)
target_link_libraries(gcnllr_native_debug PRIVATE gcnllr_memory_access recomp-diagnostics-core::core
  retro-runtime::presentation)
target_include_directories(gcnllr_native_debug PUBLIC "${GCNLLR_ROOT}/include" "${_gxr}/include"
  PRIVATE "${GCNLLR_RECOMPCORE}/Externals/picojson" "${GCNLLR_CORE_SOURCE_DIR}/include")
if(BUILD_TESTING)
  find_package(Python3 3.10 COMPONENTS Interpreter REQUIRED)
  add_executable(native_debug_fixture "${GCNLLR_ROOT}/tests/native_debug_fixture.cpp")
  target_compile_features(native_debug_fixture PRIVATE cxx_std_20)
  target_link_libraries(native_debug_fixture PRIVATE gcnllr_native_debug)
  add_test(NAME native_debug_contract COMMAND "${Python3_EXECUTABLE}"
    "${GCNLLR_ROOT}/tests/native_debug_contract.py" "$<TARGET_FILE:native_debug_fixture>")
endif()
