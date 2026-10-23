# SPDX-License-Identifier: MIT
# Keep upstream pristine. Adapt only the pinned window translation unit in the
# build tree: automated hidden rendering must continue, and stop must be able
# to join a paused event loop. GPU work and readback still execute normally.
set(_window_source "${GCNLLR_ROOT}/third_party/aurora/lib/window.cpp")
file(READ "${_window_source}" _window)
set(_hidden "if ((flags & SDL_WINDOW_HIDDEN) != 0u) {\n    return true;\n  }")
set(_wait "if (SDL_WaitEvent(&event)) {\n      process_event(event);\n    } else {\n      Log.warn(\"SDL_WaitEvent failed: {}\", SDL_GetError());\n    }")
foreach(_expected IN ITEMS _hidden _wait)
  string(FIND "${_window}" "${${_expected}}" _offset)
  if(_offset EQUAL -1)
    message(FATAL_ERROR "Pinned Aurora window adaptation no longer matches: ${_expected}")
  endif()
endforeach()
string(REPLACE "${_hidden}"
  "if ((flags & SDL_WINDOW_HIDDEN) != 0u && !SDL_GetHintBoolean(\"GCNLLR_RENDER_HIDDEN\", false)) {\n    return true;\n  }"
  _window "${_window}")
string(REPLACE "${_wait}"
  "if (SDL_WaitEventTimeout(&event, 16)) {\n      process_event(event);\n    }"
  _window "${_window}")
set(_adapted "${CMAKE_CURRENT_BINARY_DIR}/adapted/aurora_window.cpp")
file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/adapted")
file(CONFIGURE OUTPUT "${_adapted}" CONTENT "${_window}" @ONLY)
get_target_property(_sources aurora_core SOURCES)
list(REMOVE_ITEM _sources lib/window.cpp)
list(APPEND _sources "${_adapted}")
set_property(TARGET aurora_core PROPERTY SOURCES "${_sources}")
target_include_directories(aurora_core PRIVATE "${GCNLLR_ROOT}/third_party/aurora/lib")

# The pinned GX shutdown leaves these owning WebGPU objects alive until DLL
# static destruction. That releases the driver under Windows' loader lock
# (Vulkan deadlock / DXC TLS assertion). Release on the live GPU owner thread.
file(READ "${GCNLLR_ROOT}/third_party/aurora/lib/gx/gx.cpp" _gx)
set(_shutdown "void shutdown() noexcept {\n  // TODO we should probably store this all in g_state.gx instead")
string(FIND "${_gx}" "${_shutdown}" _offset)
if(_offset EQUAL -1)
  message(FATAL_ERROR "Pinned Aurora GX shutdown adaptation no longer matches")
endif()
string(REPLACE "${_shutdown}"
  "void shutdown() noexcept {\n  sPipelineLayout = {};\n  g_emptyTextureBindGroup = {};\n  sEmptyTextureView = {};\n  sEmptyTexture = {};\n  sEmptySampler = {};"
  _gx "${_gx}")
set(_adapted_gx "${CMAKE_CURRENT_BINARY_DIR}/adapted/aurora_gx.cpp")
file(CONFIGURE OUTPUT "${_adapted_gx}" CONTENT "${_gx}" @ONLY)
get_target_property(_sources aurora_gx SOURCES)
list(REMOVE_ITEM _sources lib/gx/gx.cpp)
list(APPEND _sources "${_adapted_gx}")
set_property(TARGET aurora_gx PROPERTY SOURCES "${_sources}")
target_include_directories(aurora_gx PRIVATE "${GCNLLR_ROOT}/third_party/aurora/lib/gx")
