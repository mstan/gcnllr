# SPDX-License-Identifier: MIT
# Optional Clang C objects on the existing MinGW64 machine ABI. The normal
# parent-compiler route remains available on every supported host. This is a
# build choice, not runtime dispatch or a different guest CPU representation.
function(gcnllr_native_title_objects)
  if(NOT WIN32 OR NOT CMAKE_C_COMPILER_ID STREQUAL "GNU" OR NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
    message(FATAL_ERROR "GCNLLR_FAST_TITLE_CLANG currently supports the Windows MinGW64 parent ABI only")
  endif()
  if(NOT EXISTS "${GCNLLR_FAST_TITLE_CLANG}")
    message(FATAL_ERROR "The selected native-title Clang executable does not exist")
  endif()
  get_filename_component(toolbin "${CMAKE_C_COMPILER}" DIRECTORY)
  get_filename_component(sysroot "${toolbin}/.." ABSOLUTE)
  set(objects)
  set(defs "$<TARGET_PROPERTY:gcn_boot,COMPILE_DEFINITIONS>")
  foreach(source IN LISTS GCNLLR_FAST_TITLE_SOURCES)
    if(NOT source MATCHES "\\.c$")
      message(FATAL_ERROR "The alternate native-title compiler currently accepts C sources only")
    endif()
    string(SHA256 key "${source}")
    string(SUBSTRING "${key}" 0 16 key)
    get_filename_component(stem "${source}" NAME_WE)
    set(object "${CMAKE_BINARY_DIR}/native-title-clang/${stem}-${key}.obj")
    add_custom_command(OUTPUT "${object}"
      COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_BINARY_DIR}/native-title-clang"
      COMMAND "${GCNLLR_FAST_TITLE_CLANG}" --target=x86_64-w64-windows-gnu
        "--sysroot=${sysroot}" -O3 -g0 -DNDEBUG -std=gnu11 -ffp-contract=off
        "-I${GCNLLR_FAST_TITLE_DIR}" "-I${CMAKE_CURRENT_SOURCE_DIR}/third_party/lle/runtime/include"
        "-I${CMAKE_CURRENT_SOURCE_DIR}/include"
        "$<$<BOOL:${defs}>:-D$<JOIN:${defs},;-D>>"
        -MMD -MT "${object}" -MF "${object}.d" -c "${source}" -o "${object}"
      DEPENDS "${source}" "${GCNLLR_FAST_TITLE_CLANG}"
      DEPFILE "${object}.d" VERBATIM COMMAND_EXPAND_LISTS)
    set_source_files_properties("${object}" TARGET_DIRECTORY gcn_boot
      PROPERTIES EXTERNAL_OBJECT TRUE GENERATED TRUE)
    list(APPEND objects "${object}")
  endforeach()
  # The executable is defined in the imported runtime directory. Give these
  # root-directory custom commands an explicit owning target across that seam.
  add_custom_target(gcnllr_native_title_compile DEPENDS ${objects})
  add_dependencies(gcn_boot gcnllr_native_title_compile)
  target_sources(gcn_boot PRIVATE ${objects})
endfunction()
