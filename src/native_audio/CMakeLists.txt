# SPDX-License-Identifier: MIT
get_filename_component(_gcn_audio_root "../.." ABSOLUTE BASE_DIR "${CMAKE_CURRENT_LIST_DIR}")
add_library(gcnllr_native_ai STATIC "${CMAKE_CURRENT_LIST_DIR}/ai.c")
target_include_directories(gcnllr_native_ai PUBLIC "${_gcn_audio_root}/include")
target_compile_features(gcnllr_native_ai PUBLIC c_std_11)

# The caller links exactly one gcnllr_add_native_dsp engine. Hardware/PCM
# remains this common implementation under either engine selection.
function(gcnllr_add_native_audio target engine gxruntime host_headers)
  add_library("${target}" STATIC "${_gcn_audio_root}/src/native_audio/audio.c")
  target_include_directories("${target}" PUBLIC "${_gcn_audio_root}/include"
    PRIVATE "${gxruntime}/include" "${host_headers}")
  target_link_libraries("${target}" PUBLIC gcnllr_native_ai "${engine}")
  target_compile_features("${target}" PUBLIC c_std_11)
endfunction()
