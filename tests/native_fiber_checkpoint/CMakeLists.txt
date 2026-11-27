# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.25)
project(gcnllr_fiber_checkpoint_contract LANGUAGES CXX)
get_filename_component(GCNLLR_ROOT "../.." ABSOLUTE BASE_DIR "${CMAKE_CURRENT_LIST_DIR}")
add_executable(test_native_fiber_checkpoint test_checkpoint.cpp
    "${GCNLLR_ROOT}/src/cpu/native_fiber.cpp")
target_include_directories(test_native_fiber_checkpoint PRIVATE "${GCNLLR_ROOT}/include")
target_compile_features(test_native_fiber_checkpoint PRIVATE cxx_std_20)
find_package(Threads REQUIRED)
target_link_libraries(test_native_fiber_checkpoint PRIVATE Threads::Threads)
enable_testing()
add_test(NAME native_fiber_checkpoint COMMAND test_native_fiber_checkpoint)
