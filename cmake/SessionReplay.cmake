# SPDX-License-Identifier: MIT
# Gameplay Diagnostics session recorder (beads-dvy.1.57). Linked into every
# player product; it records only when the launcher passes --session-record.
include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/SharedHostServices.cmake")

function(gcnllr_add_session_replay)
  if(TARGET gcnllr_session_replay)
    return()
  endif()
  get_filename_component(_gcnllr_session_root "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/.." ABSOLUTE)
  gcnllr_add_shared_host_service(diagnostics)
  find_package(ZLIB REQUIRED)
  add_library(gcnllr_session_replay STATIC "${_gcnllr_session_root}/src/recompcore/session_replay.cpp")
  target_include_directories(gcnllr_session_replay PUBLIC "${_gcnllr_session_root}/src/recompcore")
  target_compile_features(gcnllr_session_replay PRIVATE cxx_std_17)
  target_link_libraries(gcnllr_session_replay PUBLIC recomp-diagnostics-core::core PRIVATE ZLIB::ZLIB)
  # XXH3 is used header-only (XXH_INLINE_ALL): the title's bundled copy when
  # present, otherwise the platform header.
  if(TARGET xxHash::xxhash)
    target_include_directories(gcnllr_session_replay PRIVATE
      "$<TARGET_PROPERTY:xxHash::xxhash,INTERFACE_INCLUDE_DIRECTORIES>")
  else()
    find_path(GCNLLR_XXHASH_INCLUDE_DIR xxhash.h REQUIRED)
    target_include_directories(gcnllr_session_replay PRIVATE "${GCNLLR_XXHASH_INCLUDE_DIR}")
  endif()
  set_target_properties(gcnllr_session_replay PROPERTIES POSITION_INDEPENDENT_CODE ON)
endfunction()

function(gcnllr_add_session_replay_test)
  gcnllr_add_session_replay()
  get_filename_component(_gcnllr_session_root "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/.." ABSOLUTE)
  add_executable(test_session_replay "${_gcnllr_session_root}/tests/test_session_replay.cpp")
  target_compile_features(test_session_replay PRIVATE cxx_std_17)
  target_link_libraries(test_session_replay PRIVATE gcnllr_session_replay)
  add_test(NAME gameplay_diagnostics_session_contract
    COMMAND test_session_replay "${CMAKE_BINARY_DIR}/session-replay-test")
  set_tests_properties(gameplay_diagnostics_session_contract PROPERTIES TIMEOUT 120)
endfunction()
