# SPDX-License-Identifier: MIT
include("${CMAKE_CURRENT_LIST_DIR}/adapt_audio.cmake")
add_library(gcnllr_native_audio_host STATIC
  "${CMAKE_CURRENT_LIST_DIR}/audio_host.cpp")
target_compile_features(gcnllr_native_audio_host PRIVATE cxx_std_20)
if(GCNLLR_GAME_STATE AND GCNLLR_RECOMP_NETPLAY AND NOT GCNLLR_FUNCTION_NATIVE_SOURCES)
  target_compile_definitions(gcnllr_native_audio_host PUBLIC GCNLLR_RECOMP_ROLLBACK=1)
endif()
target_include_directories(gcnllr_native_audio_host PUBLIC "${GCNLLR_ROOT}/include"
  PRIVATE "${CMAKE_CURRENT_LIST_DIR}" "${_gxr}/include" "${_gxr}/backends/aurora")
target_link_libraries(gcnllr_native_audio_host PUBLIC recomp-audio::aurora-gpl PRIVATE SDL3::SDL3)
if(BUILD_TESTING)
  add_executable(test_native_audio_host "${GCNLLR_ROOT}/tests/test_native_audio_host.cpp")
  target_compile_features(test_native_audio_host PRIVATE cxx_std_20)
  target_include_directories(test_native_audio_host PRIVATE "${CMAKE_CURRENT_LIST_DIR}" "${_gxr}/include")
  target_link_libraries(test_native_audio_host PRIVATE gcnllr_native_audio_host SDL3::SDL3)
  if(TARGET gxruntime)
    target_link_libraries(test_native_audio_host PRIVATE gxruntime)
  else()
    target_sources(test_native_audio_host PRIVATE "${_gxr}/src/platform.c")
  endif()
  if(WIN32)
    add_custom_command(TARGET test_native_audio_host POST_BUILD
      COMMAND ${CMAKE_COMMAND} -E copy_if_different
        $<TARGET_RUNTIME_DLLS:test_native_audio_host> $<TARGET_FILE_DIR:test_native_audio_host>
      COMMAND_EXPAND_LISTS)
  endif()
  add_test(NAME native_audio_host_contract COMMAND test_native_audio_host)
  add_test(NAME native_audio_host_controls COMMAND test_native_audio_host --controls)
  set_tests_properties(native_audio_host_contract native_audio_host_controls PROPERTIES TIMEOUT 0)
endif()
