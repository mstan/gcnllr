# SPDX-License-Identifier: MIT
get_filename_component(_gcn_dsp_consumer "../.." ABSOLUTE BASE_DIR "${CMAKE_CURRENT_LIST_DIR}")
set(GC_DSP_DONOR_HOST_DIR "${_gcn_dsp_consumer}/third_party/bluewake/runtime/host/src" CACHE PATH "Pinned DSP donor host headers")
set(_dsp_core "${GCNLLR_CORE_SOURCE_DIR}")
if(NOT _dsp_core)
  set(_dsp_core "${_gcn_dsp_consumer}/third_party/lle/runtime")
endif()
include("${_dsp_core}/dsp_lle/native/CMakeLists.txt")
