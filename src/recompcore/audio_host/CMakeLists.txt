# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.25)
project(gcnllr_audio_host_contract LANGUAGES C CXX)
include(CTest)
get_filename_component(GCNLLR_ROOT "../../.." ABSOLUTE BASE_DIR "${CMAKE_CURRENT_LIST_DIR}")
set(_gxr "${GCNLLR_RECOMPCORE}/GXRuntime")
find_package(SDL3 CONFIG REQUIRED)
include("${CMAKE_CURRENT_LIST_DIR}/../audio_host.cmake")
