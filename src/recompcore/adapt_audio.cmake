# SPDX-License-Identifier: MIT
# Reuse the complete pinned output pipeline. Keep the donor checkout intact;
# expose host pacing explicitly and retain original PCM cadence (no stretch).
set(_gcnllr_audio_original "${_gxr}/backends/aurora/aurora_audio.cpp")
file(READ "${_gcnllr_audio_original}" _gcnllr_audio)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_gcnllr_audio_original}")
set(_gcnllr_stretch [=[    static const bool enabled = [] {
        const char* env = std::getenv("DOL_AUDIO_STRETCH");
        return env == nullptr || env[0] != '0';
    }();
    return enabled;]=])
set(_gcnllr_throttle [=[    static const bool no_throttle = [] {
        const char* env = std::getenv("DOL_AUDIO_NO_THROTTLE");
        return env != nullptr && env[0] != '\0' && env[0] != '0';
    }();]=])
foreach(_gcnllr_expected IN ITEMS _gcnllr_stretch _gcnllr_throttle)
  string(FIND "${_gcnllr_audio}" "${${_gcnllr_expected}}" _gcnllr_found)
  if(_gcnllr_found EQUAL -1)
    message(FATAL_ERROR "Pinned audio adaptation differs: ${_gcnllr_expected}")
  endif()
endforeach()
string(REPLACE "${_gcnllr_stretch}" "    return false;" _gcnllr_audio "${_gcnllr_audio}")
string(REPLACE "${_gcnllr_throttle}" "    const bool no_throttle = gcn_native_audio_host_unpaced();" _gcnllr_audio "${_gcnllr_audio}")
set(_gcnllr_stream "    g_audio_playing = false;\n    if (!g_audio_stream) {")
string(FIND "${_gcnllr_audio}" "${_gcnllr_stream}" _gcnllr_stream_found)
if(_gcnllr_stream_found EQUAL -1)
  message(FATAL_ERROR "Pinned audio stream-open observation differs")
endif()
string(REPLACE "${_gcnllr_stream}"
  "    g_audio_playing = false;\n    if (g_audio_stream && !gcn_native_audio_host_observe_stream(g_audio_stream)) {\n        SDL_DestroyAudioStream(g_audio_stream);\n        g_audio_stream = nullptr;\n    }\n    if (!g_audio_stream) {"
  _gcnllr_audio "${_gcnllr_audio}")
string(REPLACE "#include \"aurora_backend_private.h\"" "#include \"audio_host_private.hpp\""
  _gcnllr_audio "${_gcnllr_audio}")
string(PREPEND _gcnllr_audio "#include \"gcnllr/native_audio_host.h\"\n")
set(GCNLLR_ADAPTED_AUDIO "${CMAKE_BINARY_DIR}/gcnllr-system/adapted/aurora_audio.cpp")
file(CONFIGURE OUTPUT "${GCNLLR_ADAPTED_AUDIO}" CONTENT "${_gcnllr_audio}" @ONLY)
