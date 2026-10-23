get_filename_component(GCNLLR_ROOT "../.." ABSOLUTE BASE_DIR "${CMAKE_CURRENT_LIST_DIR}")
include("${CMAKE_CURRENT_LIST_DIR}/adapt_window.cmake")
set(GCNLLR_GPU_BACKEND "auto" CACHE STRING "Native GPU backend: auto, d3d12 or vulkan")
if(NOT GCNLLR_GPU_BACKEND MATCHES "^(auto|d3d12|vulkan)$")
  message(FATAL_ERROR "Unknown native GPU backend: ${GCNLLR_GPU_BACKEND}")
endif()
add_library(gcnllr-native-gx SHARED "${CMAKE_CURRENT_LIST_DIR}/gx.cpp" "${CMAKE_CURRENT_LIST_DIR}/gpu_bridge.cpp")
if(GCNLLR_GPU_BACKEND STREQUAL "vulkan")
  target_compile_definitions(gcnllr-native-gx PRIVATE GCNLLR_GPU_VULKAN=1)
elseif(GCNLLR_GPU_BACKEND STREQUAL "d3d12")
  if(NOT WIN32)
    message(FATAL_ERROR "D3D12 requires Windows")
  endif()
  target_compile_definitions(gcnllr-native-gx PRIVATE GCNLLR_GPU_D3D12=1)
endif()
set_target_properties(gcnllr-native-gx PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/gcnllr-services"
  LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/gcnllr-services")
target_compile_features(gcnllr-native-gx PRIVATE cxx_std_20)
target_include_directories(gcnllr-native-gx PRIVATE "${GCNLLR_ROOT}/include" "${GXRUNTIME_DIR}/graphics/aurora/lib")
target_link_libraries(gcnllr-native-gx PRIVATE
  aurora::core aurora::gx aurora::vi aurora::pad aurora::si
  GXRuntime::retail_gx_frontend GXRuntime::gxcore absl::flat_hash_map)
if(WIN32)
  target_link_libraries(gcnllr-native-gx PRIVATE avrt)
  add_custom_command(TARGET gcnllr-native-gx POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
      $<TARGET_RUNTIME_DLLS:gcnllr-native-gx> $<TARGET_FILE_DIR:gcnllr-native-gx>
    COMMAND_EXPAND_LISTS)
endif()
