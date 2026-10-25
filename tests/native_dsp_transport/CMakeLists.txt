# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.25)
project(gcnllr_dsp_transport_contract LANGUAGES CXX)
get_filename_component(GCNLLR_ROOT "../.." ABSOLUTE BASE_DIR "${CMAKE_CURRENT_LIST_DIR}")
# Compile the production wrapper against a recording implementation of its real
# donor C interface. This deliberately has no firmware, DSP or mixer dependency.
add_executable(test_hle_transport test_hle_transport.cpp
    "${GCNLLR_ROOT}/src/native_dsp/hle_engine.cpp")
target_include_directories(test_hle_transport PRIVATE "${GCNLLR_ROOT}/include"
    "${GCNLLR_ROOT}/third_party/bluewake/runtime/host/src")
target_compile_features(test_hle_transport PRIVATE cxx_std_20)
enable_testing()
add_test(NAME hle_transport COMMAND test_hle_transport)
