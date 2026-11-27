# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.25)
project(gcnllr_dsp_transport_contract LANGUAGES CXX)
get_filename_component(GCNLLR_ROOT "../.." ABSOLUTE BASE_DIR "${CMAKE_CURRENT_LIST_DIR}")
set(GCN_DSP_PROVIDER_ROOT "${GCNLLR_ROOT}/third_party/lle/runtime/dsp_lle" CACHE PATH "Shared DSP provider")
set(GC_DSP_DONOR_HOST_DIR "${GCNLLR_ROOT}/third_party/bluewake/runtime/host/src" CACHE PATH "Pinned donor C header")
# Compile the production wrapper against a recording implementation of its real
# donor C interface. This deliberately has no firmware, DSP or mixer dependency.
add_executable(test_hle_transport test_hle_transport.cpp
    "${GCN_DSP_PROVIDER_ROOT}/native/hle_engine.cpp")
target_include_directories(test_hle_transport PRIVATE "${GCN_DSP_PROVIDER_ROOT}/include"
    "${GC_DSP_DONOR_HOST_DIR}")
target_compile_features(test_hle_transport PRIVATE cxx_std_20)
enable_testing()
add_test(NAME hle_transport COMMAND test_hle_transport)
