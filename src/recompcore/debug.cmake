# SPDX-License-Identifier: MIT
add_library(gcnllr_native_debug STATIC "${CMAKE_CURRENT_LIST_DIR}/debug.cpp")
target_compile_features(gcnllr_native_debug PRIVATE cxx_std_20)
target_link_libraries(gcnllr_native_debug PRIVATE gcnllr_memory_access)
target_include_directories(gcnllr_native_debug PUBLIC "${GCNLLR_ROOT}/include" "${_gxr}/include"
  PRIVATE "${GCNLLR_RECOMPCORE}/Externals/picojson")
if(WIN32)
  target_link_libraries(gcnllr_native_debug PRIVATE ws2_32)
endif()
if(BUILD_TESTING)
  find_package(Python3 3.10 COMPONENTS Interpreter REQUIRED)
  add_executable(native_debug_fixture "${GCNLLR_ROOT}/tests/native_debug_fixture.cpp")
  target_compile_features(native_debug_fixture PRIVATE cxx_std_20)
  target_link_libraries(native_debug_fixture PRIVATE gcnllr_native_debug)
  add_test(NAME native_debug_contract COMMAND "${Python3_EXECUTABLE}"
    "${GCNLLR_ROOT}/tests/native_debug_contract.py" "$<TARGET_FILE:native_debug_fixture>")
  set_tests_properties(native_debug_contract PROPERTIES TIMEOUT 15)
endif()
