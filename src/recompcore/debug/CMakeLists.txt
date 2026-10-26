# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.25)
project(gcnllr_native_debug_contract LANGUAGES CXX)
include(CTest)
get_filename_component(GCNLLR_ROOT "../../.." ABSOLUTE BASE_DIR "${CMAKE_CURRENT_LIST_DIR}")
set(_gxr "${GCNLLR_RECOMPCORE}/GXRuntime")
include("${CMAKE_CURRENT_LIST_DIR}/../debug.cmake")
