# SPDX-License-Identifier: MIT
# Only titles with a declared client enter this file. Build the handheld
# as its own DLL so its SDL2 renderer never shares symbols with SDL3.
include_guard(GLOBAL)
set(GCNLLR_GBA_ROOT "" CACHE PATH "Local gbarecomp checkout for embedded builds")
if(NOT GCNLLR_GBA_ROOT)
    include(FetchContent)
    FetchContent_Declare(gcnllr_gba
        GIT_REPOSITORY https://github.com/mstan/gbarecomp.git
        GIT_TAG 054f5d76c78cbd8aa7db0886d65ddbbd9d525984
        GIT_SUBMODULES external/arm-recomp-core
            external/shared-cores/recomp-audio-core external/shared-cores/recomp-input-core
            external/shared-cores/recomp-persistence-core external/shared-cores/recomp-mod-core
            external/shared-cores/recomp-diagnostics-core external/shared-cores/recomp-presentation-core
        SOURCE_SUBDIR do-not-add-automatically)
    FetchContent_MakeAvailable(gcnllr_gba)
    set(GCNLLR_GBA_ROOT "${gcnllr_gba_SOURCE_DIR}")
endif()
if(NOT EXISTS "${GCNLLR_GBA_ROOT}/cmake/GbaMultiboot.cmake")
    message(FATAL_ERROR "The selected gbarecomp revision lacks multiboot. Set GCNLLR_GBA_ROOT to a checkout with embedded support.")
endif()
function(gcnllr_add_handhelds)
    set(GBARECOMP_EMBEDDED ON CACHE BOOL "Embed the handheld runtime" FORCE)
    set(GBARECOMP_BUILD_PROFILE release CACHE STRING "Optimized linked handhelds" FORCE)
    set(GBARECOMP_READER_UI_ROOT "${CMAKE_CURRENT_LIST_DIR}/../external/recomp-ui")
    set(GBARECOMP_LINK_CARTRIDGE "${GCNLLR_GBA_CARTRIDGE}")
    if(GCNLLR_GBA_LINK_CODE)
        set(GBARECOMP_LINK_CODE "${GCNLLR_GBA_LINK_CODE}")
        set(GBARECOMP_LINK_STREAM_OFFSET "${GCNLLR_GBA_STREAM_OFFSET}")
    endif()
    set(GBARECOMP_MULTIBOOT_DIR "${GCNLLR_GBA_PROGRAM}")
    add_subdirectory("${GCNLLR_GBA_ROOT}" "${CMAKE_BINARY_DIR}/handheld" EXCLUDE_FROM_ALL)
endfunction()
gcnllr_add_handhelds()
if(GCNLLR_GBA_CAMERA_MASK)
    target_compile_definitions(gbarecomp_host PRIVATE GBARECOMP_CAMERA_MASK=${GCNLLR_GBA_CAMERA_MASK})
endif()
if(GCNLLR_GBA_HUD_ROWS)
    target_compile_definitions(gbarecomp_host PRIVATE
        GBARECOMP_HUD_BACKGROUND=${GCNLLR_GBA_HUD_BACKGROUND}
        GBARECOMP_HUD_ROWS=${GCNLLR_GBA_HUD_ROWS})
endif()

set(_licenses "${CMAKE_BINARY_DIR}/handheld-notices")
foreach(_name IN ITEMS LICENSE THIRD_PARTY_ATTRIBUTION.md)
    configure_file("${GCNLLR_GBA_ROOT}/${_name}" "${_licenses}/gbarecomp-${_name}" COPYONLY)
endforeach()
# Ship the existing MPL text and the corresponding adapted sources.
foreach(_file IN ITEMS third_party/MPL-2.0.txt src/runtime/bios_hle.h src/runtime/bios_hle.cpp src/gba/gba_ereader.cpp)
    configure_file("${GCNLLR_GBA_ROOT}/${_file}" "${_licenses}/${_file}" COPYONLY)
endforeach()
foreach(_provider IN ITEMS arm-recomp-core shared-cores/recomp-mod-core shared-cores/recomp-input-core
                           shared-cores/recomp-audio-core shared-cores/recomp-persistence-core
                           shared-cores/recomp-diagnostics-core shared-cores/recomp-presentation-core)
    get_filename_component(_label "${_provider}" NAME)
    foreach(_name IN ITEMS LICENSE LICENSE-SCOPE.md)
        configure_file("${GCNLLR_GBA_ROOT}/external/${_provider}/${_name}"
                       "${_licenses}/${_label}-${_name}" COPYONLY)
    endforeach()
endforeach()
if(WIN32)
    get_filename_component(_sdl_prefix "${SDL2_INCLUDE_DIR}/../.." ABSOLUTE)
    find_file(GCNLLR_SDL2_NOTICE NAMES LICENSE.txt PATHS "${_sdl_prefix}/share/licenses/SDL2" REQUIRED)
    configure_file("${GCNLLR_SDL2_NOTICE}" "${_licenses}/SDL2-LICENSE.txt" COPYONLY)
endif()
