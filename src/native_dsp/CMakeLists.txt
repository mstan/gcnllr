# SPDX-License-Identifier: MIT
get_filename_component(_gcn_dsp_consumer "../.." ABSOLUTE BASE_DIR "${CMAKE_CURRENT_LIST_DIR}")
set(GC_DSP_DONOR_HOST_DIR "${_gcn_dsp_consumer}/third_party/bluewake/runtime/host/src" CACHE PATH "Pinned DSP donor host headers")
include("${_gcn_dsp_consumer}/third_party/lle/runtime/dsp_lle/native/CMakeLists.txt")
