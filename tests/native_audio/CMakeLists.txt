# SPDX-License-Identifier: MIT
# Include from an engine test graph; use actual engine and donor DMA code.
get_filename_component(_audio_root "../.." ABSOLUTE BASE_DIR "${CMAKE_CURRENT_LIST_DIR}")
if(NOT TARGET "${GCNLLR_DSP_TEST_ENGINE}" OR NOT EXISTS "${GCNLLR_DSP_TEST_GXRUNTIME}/src/audio_dma.c")
  message(FATAL_ERROR "Supply an actual engine target and pinned GXRuntime")
endif()
enable_language(C)
include("${_audio_root}/src/native_audio/CMakeLists.txt")
gcnllr_add_native_audio(native_audio_contract "${GCNLLR_DSP_TEST_ENGINE}"
  "${GCNLLR_DSP_TEST_GXRUNTIME}" "${_audio_root}/third_party/bluewake/runtime/host/src")
add_executable(test_native_audio "${CMAKE_CURRENT_LIST_DIR}/test_audio.c"
  "${GCNLLR_DSP_TEST_GXRUNTIME}/src/audio_dma.c")
target_include_directories(test_native_audio PRIVATE "${GCNLLR_DSP_TEST_GXRUNTIME}/include")
target_link_libraries(test_native_audio PRIVATE native_audio_contract)
set_target_properties(test_native_audio PROPERTIES LINKER_LANGUAGE CXX)
if(WIN32)
  target_compile_definitions(test_native_audio PRIVATE _CRT_SECURE_NO_WARNINGS)
endif()
if(CMAKE_C_COMPILER_FRONTEND_VARIANT STREQUAL "GNU")
  target_compile_options(test_native_audio PRIVATE -Wall -Wextra -Werror -UNDEBUG)
else()
  target_compile_options(test_native_audio PRIVATE /UNDEBUG)
endif()
