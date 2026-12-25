# SPDX-License-Identifier: MIT
set(ymfm "${PROJECT_SOURCE_DIR}/third_party/ymfm/src")
target_include_directories(vgm_engine PRIVATE "${ymfm}")

# Work from normalized pinned text so that Git's Windows line endings are immaterial.
function(read_ymfm name hash)
    set(path "${ymfm}/ymfm_${name}.cpp")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${path}")
    file(READ "${path}" source)
    string(SHA256 actual "${source}")
    if(NOT actual STREQUAL hash)
        message(FATAL_ERROR "Review changed ymfm source before filtering ${path}")
    endif()
    set(source "${source}" PARENT_SCOPE)
endfunction()

set(emu "${PROJECT_SOURCE_DIR}/third_party/emu2413")
foreach(unit IN ITEMS emu2413.c opl.cpp)
    configure_file("generated/${unit}" "${unit}" COPYONLY)
endforeach()
if(VGM_CORE_EMU2413 OR (VGM_CORE_YMFM AND VGM_CORE_OPLL))
    target_sources(vgm_engine PRIVATE cores/opll_bank.cpp)
    target_include_directories(vgm_engine PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
endif()
if(VGM_CORE_EMU2413)
    target_sources(vgm_engine PRIVATE cores/emu2413.cpp "${CMAKE_CURRENT_BINARY_DIR}/emu2413.c")
    target_include_directories(vgm_engine PRIVATE "${emu}")
    target_compile_definitions(vgm_engine PRIVATE VGM_CORE_EMU2413)
    if(UNIX AND NOT APPLE)
        target_link_libraries(vgm_engine PRIVATE m)
    endif()
endif()

if(VGM_CORE_YMFM AND (VGM_CORE_OPLL OR VGM_CORE_YAMAHA))
    target_sources(vgm_engine PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/opl.cpp"
        "${ymfm}/ymfm_adpcm.cpp" "${ymfm}/ymfm_pcm.cpp")
    if(VGM_CORE_OPLL)
        target_sources(vgm_engine PRIVATE cores/opll.cpp)
        target_compile_definitions(vgm_engine PRIVATE VGM_CORE_OPLL)
    endif()
endif()

if(VGM_CORE_YMFM AND VGM_CORE_YAMAHA)
    target_sources(vgm_engine PRIVATE cores/yamaha.cpp cores/opm_pitch.cpp "${ymfm}/ymfm_opm.cpp"
        "${ymfm}/ymfm_opn.cpp" "${ymfm}/ymfm_ssg.cpp")
    target_compile_definitions(vgm_engine PRIVATE VGM_CORE_YAMAHA)
elseif(VGM_CORE_YMFM AND VGM_CORE_OPN2)
    read_ymfm(opn 5dc345397c00c86e8313ba682e502f6fa8a0bf9998b11d406659481087d233ec)
    # Keep OPN registers and OPN2. The other devices would pull in SSG and ADPCM.
    string(FIND "${source}" "//  SSG RESAMPLER" start)
    string(FIND "${source}" "//  YM2612" end)
    string(SUBSTRING "${source}" 0 ${start} prefix)
    string(SUBSTRING "${source}" ${end} -1 suffix)
    file(CONFIGURE OUTPUT opn.cpp CONTENT "@prefix@\n@suffix@" @ONLY)
    target_sources(vgm_engine PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/opn.cpp")
endif()
if(VGM_CORE_YMFM AND VGM_CORE_OPN2)
    target_sources(vgm_engine PRIVATE cores/opn2.cpp)
    target_compile_definitions(vgm_engine PRIVATE VGM_CORE_OPN2)
endif()

# Only the ymfm translation units include its unused CRT debug WAV writer.
if(WIN32)
    set_source_files_properties(cores/opll.cpp cores/opn2.cpp cores/yamaha.cpp cores/opm_pitch.cpp
        "${ymfm}/ymfm_opm.cpp" "${ymfm}/ymfm_opn.cpp" "${ymfm}/ymfm_ssg.cpp"
        "${CMAKE_CURRENT_BINARY_DIR}/opl.cpp" "${CMAKE_CURRENT_BINARY_DIR}/opn.cpp"
        "${ymfm}/ymfm_adpcm.cpp" "${ymfm}/ymfm_pcm.cpp"
        PROPERTIES COMPILE_DEFINITIONS _CRT_SECURE_NO_WARNINGS)
endif()
