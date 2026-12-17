# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.25)
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_LIST_DIR)
  project(gcnllr_software_gx LANGUAGES C)
  include(CTest)
endif()
if(NOT CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  message(FATAL_ERROR "The maintained software raster currently requires GCC or Clang C extensions")
endif()
find_package(Python3 3.10 COMPONENTS Interpreter REQUIRED)
get_filename_component(_root "../.." ABSOLUTE BASE_DIR "${CMAKE_CURRENT_LIST_DIR}")
if(NOT GCNLLR_SOFTWARE_GX_BINARY_DIR)
  set(GCNLLR_SOFTWARE_GX_BINARY_DIR "${CMAKE_CURRENT_BINARY_DIR}")
endif()
set(_generated "${GCNLLR_SOFTWARE_GX_BINARY_DIR}/adapted")
execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_LIST_DIR}/prepare.py" --out "${_generated}"
  RESULT_VARIABLE _prepared OUTPUT_QUIET ERROR_VARIABLE _prepare_error)
if(NOT _prepared EQUAL 0)
  message(FATAL_ERROR "Software GX private adaptation failed: ${_prepare_error}")
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${CMAKE_CURRENT_LIST_DIR}/prepare.py" "${CMAKE_CURRENT_LIST_DIR}/copy.inc"
  "${CMAKE_CURRENT_LIST_DIR}/provider.c" "${CMAKE_CURRENT_LIST_DIR}/provider.h"
  "${CMAKE_CURRENT_LIST_DIR}/device.h" "${CMAKE_CURRENT_LIST_DIR}/platform.h"
  "${CMAKE_CURRENT_LIST_DIR}/test_provider.py" "${CMAKE_CURRENT_LIST_DIR}/test_prepare.py"
  "${CMAKE_CURRENT_LIST_DIR}/sdl_display.cpp" "${CMAKE_CURRENT_LIST_DIR}/sdl_display.h"
  "${CMAKE_CURRENT_LIST_DIR}/test_sdl_display.py"
  "${CMAKE_CURRENT_LIST_DIR}/README.md"
  "${_root}/third_party/lle/runtime/src/gx.c" "${_root}/third_party/lle/runtime/src/gx_raster.c"
  "${_root}/third_party/lle/runtime/include/gx/gx_raster.h")
add_library(gcnllr-software-gx SHARED "${CMAKE_CURRENT_LIST_DIR}/provider.c" "${_generated}/gx_raster.c")
target_include_directories(gcnllr-software-gx PRIVATE "${CMAKE_CURRENT_LIST_DIR}" "${_generated}" "${_root}/include")
target_compile_features(gcnllr-software-gx PRIVATE c_std_11)
target_compile_options(gcnllr-software-gx PRIVATE -O2 -ffp-contract=off)
if(WIN32)
  target_compile_definitions(gcnllr-software-gx PRIVATE _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_DEPRECATE)
endif()
if(NOT WIN32)
  target_link_libraries(gcnllr-software-gx PRIVATE m)
endif()
set_target_properties(gcnllr-software-gx PROPERTIES C_VISIBILITY_PRESET hidden
  RUNTIME_OUTPUT_DIRECTORY "${GCNLLR_SOFTWARE_GX_BINARY_DIR}"
  LIBRARY_OUTPUT_DIRECTORY "${GCNLLR_SOFTWARE_GX_BINARY_DIR}")
if(BUILD_TESTING)
  add_test(NAME software_gx_provider_contract COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_LIST_DIR}/test_provider.py" --library "$<TARGET_FILE:gcnllr-software-gx>")
  set_tests_properties(software_gx_provider_contract PROPERTIES TIMEOUT 45)
  add_test(NAME software_gx_source_identity COMMAND "${Python3_EXECUTABLE}"
    "${CMAKE_CURRENT_LIST_DIR}/test_prepare.py")
endif()

# This host-only presenter can be selected by the parent after its SDL3 target
# exists. It neither fetches SDL nor links Dawn/Aurora/guest GX execution.
option(GCNLLR_SOFTWARE_GX_SDL_DISPLAY "Build the SDL3 display for software GX" OFF)
if(GCNLLR_SOFTWARE_GX_SDL_DISPLAY)
  if(NOT TARGET SDL3::SDL3)
    message(FATAL_ERROR "The software presenter requires the existing SDL3::SDL3 target")
  endif()
  if(NOT CMAKE_CXX_COMPILER_LOADED)
    enable_language(CXX)
  endif()
  add_library(gcnllr-software-display-sdl SHARED "${CMAKE_CURRENT_LIST_DIR}/sdl_display.cpp")
  foreach(_core IN ITEMS recomp-input::core retro-runtime::presentation)
    if(NOT TARGET ${_core})
      message(FATAL_ERROR "The software presenter requires the pinned ${_core} target")
    endif()
  endforeach()
  target_include_directories(gcnllr-software-display-sdl PRIVATE "${_root}/include"
    "${_root}/third_party/lle/runtime/native/gx" "${_root}/third_party/lle/runtime/include")
  target_compile_features(gcnllr-software-display-sdl PRIVATE cxx_std_20)
  target_link_libraries(gcnllr-software-display-sdl PRIVATE SDL3::SDL3 recomp-input::core
    retro-runtime::presentation)
  set_target_properties(gcnllr-software-display-sdl PROPERTIES CXX_VISIBILITY_PRESET hidden
    RUNTIME_OUTPUT_DIRECTORY "${GCNLLR_SOFTWARE_GX_BINARY_DIR}"
    LIBRARY_OUTPUT_DIRECTORY "${GCNLLR_SOFTWARE_GX_BINARY_DIR}")
  if(WIN32)
    add_custom_command(TARGET gcnllr-software-display-sdl POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_RUNTIME_DLLS:gcnllr-software-display-sdl> $<TARGET_FILE_DIR:gcnllr-software-display-sdl>
      COMMAND_EXPAND_LISTS)
  endif()
  if(BUILD_TESTING)
    add_test(NAME software_sdl_display_contract COMMAND "${Python3_EXECUTABLE}"
      "${CMAKE_CURRENT_LIST_DIR}/test_sdl_display.py" --library "$<TARGET_FILE:gcnllr-software-display-sdl>")
    set_tests_properties(software_sdl_display_contract PROPERTIES TIMEOUT 45 ENVIRONMENT "SDL_AUDIO_DRIVER=dummy;PYTHONDONTWRITEBYTECODE=1")
  endif()
endif()
