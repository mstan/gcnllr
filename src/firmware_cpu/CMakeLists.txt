# SPDX-License-Identifier: MIT
cmake_minimum_required(VERSION 3.25)
project(gcnllr_bios_cpu LANGUAGES C)
get_filename_component(GCNLLR_ROOT "../.." ABSOLUTE BASE_DIR "${CMAKE_CURRENT_LIST_DIR}")
set(GAME_ID GCNIPL)
set(BLUEWAKE_FIXED_CPU ON)
set(BLUEWAKE_FIXED_MEM1 ON)
set(BLUEWAKE_GATHER_PIPE ON)
option(GCNLLR_LOCAL_FIRMWARE_SERVICES "Own native SDK/GX services with fixed CPU/MEM1" OFF)
set(_donor "${GCNLLR_ROOT}/third_party/bluewake/cmake/composite")
set(_runtime "${GCNLLR_RECOMPCORE}/GXRuntime")
if(NOT EXISTS "${GCNLLR_FIRMWARE_ATTACHMENT}" OR NOT EXISTS "${GCNLLR_NATIVE_MEMORY_INCLUDE}/core/cpu.h")
  message(FATAL_ERROR "Use the verified BIOS native module producer")
endif()
add_library(gGCNIPL_recomp SHARED storage.c "${_donor}/guest_cpu.c" "${_donor}/gather_pipe.c"
  "${GCNLLR_ROOT}/src/recompcore/memory_access.c"
  "${_runtime}/src/core/cpu.c" "${_runtime}/src/core/cpu_exception.c"
  "${_runtime}/src/core/cpu_interpreter.c" "${_runtime}/src/core/cpu_interpreter_table.c"
  "${_runtime}/src/core/cpu_interpreter_float.c" "${_runtime}/src/core/cpu_interpreter_integer.c")
set_target_properties(gGCNIPL_recomp PROPERTIES PREFIX "" OUTPUT_NAME "gcnllr-bios-cpu"
  C_STANDARD 11 C_VISIBILITY_PRESET hidden)
target_include_directories(gGCNIPL_recomp BEFORE PRIVATE "${GCNLLR_NATIVE_MEMORY_INCLUDE}" "${GCNLLR_ROOT}/include")
target_include_directories(gGCNIPL_recomp PRIVATE "${_runtime}/include" "${_runtime}/src/core" "${_donor}"
  "${GCNLLR_RECOMPCORE}/Source/Core/Core/PowerPC/StaticRecomp")
target_compile_definitions(gGCNIPL_recomp PRIVATE GCNLLR_MEMORY_FIXED=1 GCNLLR_MEMORY_EAGER=0 BLUEWAKE_GATHER_PIPE=1)
target_compile_definitions(gGCNIPL_recomp PRIVATE GCNLLR_LOCAL_FIRMWARE_SERVICES=$<BOOL:${GCNLLR_LOCAL_FIRMWARE_SERVICES}>)
# Core operation helpers use CPUState.ram_size; only the actual storage and
# generated firmware use a fixed-address MEM1 object, bounded to physical RAM.
set_source_files_properties("${_donor}/guest_cpu.c" PROPERTIES
  COMPILE_DEFINITIONS "BW_GUEST_MEM1=bw_guest_mem1;BW_GUEST_MEM1_SIZE=0x01800000u")
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(gGCNIPL_recomp PRIVATE -O2 -ffp-contract=off)
endif()
if(CMAKE_C_COMPILER_ID STREQUAL "Clang")
  target_compile_options(gGCNIPL_recomp PRIVATE -fno-slp-vectorize)
elseif(CMAKE_C_COMPILER_ID STREQUAL "GNU")
  target_compile_options(gGCNIPL_recomp PRIVATE -fno-tree-slp-vectorize)
endif()
if(CMAKE_C_COMPILER_ID STREQUAL "Clang" AND CMAKE_C_COMPILER_VERSION VERSION_GREATER_EQUAL 17 AND
   CMAKE_C_COMPILER_VERSION VERSION_LESS 18)
  target_compile_options(gGCNIPL_recomp PRIVATE -mllvm -large-interval-freq-threshold=10)
endif()
if(WIN32)
  target_compile_definitions(gGCNIPL_recomp PRIVATE _CRT_SECURE_NO_WARNINGS)
  set(_core_exports ppc_set_mem_write_journal ppc_guest_alias_clear ppc_guest_alias_add ppc_guest_alias_add_shared
      ppc_guest_alias_get_storage ppc_guest_alias_remove ppc_guest_alias_resolve)
  if(MINGW)
    # GNU ld exports the dllexport entries plus this definition file; the
    # module carries its own libgcc so it adds no runtime library to the host.
    list(JOIN _core_exports "\n  " _export_lines)
    file(WRITE "${CMAKE_BINARY_DIR}/core-exports.def" "EXPORTS\n  ${_export_lines}\n")
    target_sources(gGCNIPL_recomp PRIVATE "${CMAKE_BINARY_DIR}/core-exports.def")
    target_link_options(gGCNIPL_recomp PRIVATE -static-libgcc "LINKER:-Map=${CMAKE_BINARY_DIR}/native.map")
  else()
    foreach(_symbol IN LISTS _core_exports)
      target_link_options(gGCNIPL_recomp PRIVATE "LINKER:/EXPORT:${_symbol}")
    endforeach()
    target_link_options(gGCNIPL_recomp PRIVATE "LINKER:/MAP:${CMAKE_BINARY_DIR}/native.map")
  endif()
  file(GLOB _core_sources "${_runtime}/src/core/cpu*.c")
  set_property(SOURCE ${_core_sources} APPEND PROPERTY COMPILE_OPTIONS
    -include "${_donor}/../../windows/compat/bw_getenv_cache.h")
else()
  target_link_libraries(gGCNIPL_recomp PRIVATE m)
endif()
include("${GCNLLR_FIRMWARE_ATTACHMENT}")
if(GCNLLR_LOCAL_FIRMWARE_SERVICES)
  include("${CMAKE_CURRENT_LIST_DIR}/local_services.cmake")
endif()
