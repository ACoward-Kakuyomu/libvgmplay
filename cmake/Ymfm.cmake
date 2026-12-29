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
    set(opl_source "${CMAKE_CURRENT_BINARY_DIR}/opl.cpp")
    if(VGM_CORE_YAMAHA)
        # Instrument a second copy so the filtered bank source remains reproducible.
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ymfm}/ymfm_opl.h")
        file(READ "${ymfm}/ymfm_opl.h" header)
        string(SHA256 actual "${header}")
        if(NOT actual STREQUAL "4a3f9e49c333fd1eb2773e785fb425d7fc5023b3e880ca26224128a5817e0440")
            message(FATAL_ERROR "Review changed ymfm OPL header before instrumenting")
        endif()
        # Keep the original engine and OFF path unchanged. Reuse the two
        # channel loops in an OPL-only subclass with one observer per add.
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ymfm}/ymfm_fm.ipp")
        file(READ "${ymfm}/ymfm_fm.ipp" fm)
        string(SHA256 actual "${fm}")
        if(NOT actual STREQUAL "a0b2af154f0e7b2521fc4306f79caf96e97c42078b2859c7019c0e81b972dde7")
            message(FATAL_ERROR "Review changed ymfm FM output loop before instrumenting")
        endif()
        string(FIND "${fm}" "void fm_engine_base<RegisterType>::output(" start)
        string(SUBSTRING "${fm}" ${start} -1 body)
        string(FIND "${body}" "\n}" end)
        math(EXPR length "${end} + 2")
        string(SUBSTRING "${body}" 0 ${length} body)
        string(REPLACE "void fm_engine_base<RegisterType>::output(output_data &output,"
            "template<class Observe> void observe_output(Observe observe, typename Base::output_data &output,"
            body "${body}")
        string(REPLACE "#if (YMFM_DEBUG_LOG_WAVFILES)\n\t\t\t\tauto reference = output;\n#endif"
            "                auto reference = output;" body "${body}")
        string(REPLACE "#if (YMFM_DEBUG_LOG_WAVFILES)\n\t\t\t\tm_wavfile[chnum].add(output, reference);"
            "                observe(chnum, reference);\n#if (YMFM_DEBUG_LOG_WAVFILES)\n                this->m_wavfile[chnum].add(output, reference);"
            body "${body}")
        string(CONFIGURE [=[
namespace ymfm
{
// libvgmplay: adapt ymfm_fm.ipp output for single-pass OPL observation.
template<class Base> class opl_meter_engine : public Base
{
    using Base::CHANNELS;
    using Base::OPERATORS;
    using Base::m_active_channels;
    using Base::m_regs;
    using Base::m_operator;
    using Base::m_channel;
public:
    using Base::Base;
    @body@
};
]=] meter @ONLY)
        string(REPLACE "namespace ymfm\n{" "${meter}" header "${header}")
        string(REPLACE "fm_engine m_fm;" "opl_meter_engine<fm_engine> m_fm;" header "${header}")
        file(READ "${opl_source}" source)
        string(REPLACE "void generate(output_data *output, uint32_t numsamples = 1);"
            "void generate(output_data *output, uint32_t numsamples = 1, float (*peaks)[OUTPUTS] = nullptr);"
            header "${header}")
        string(REPLACE "::generate(output_data *output, uint32_t numsamples)"
            "::generate(output_data *output, uint32_t numsamples, [[maybe_unused]] float (*peaks)[OUTPUTS])"
            source "${source}")
        foreach(shift IN ITEMS 0 1)
            string(REPLACE "m_fm.output(output->clear(), ${shift}, 32767, fm_engine::ALL_CHANNELS);"
                "vgm::opl_output(m_fm, output->clear(), ${shift}, peaks);" source "${source}")
        endforeach()
        string(REPLACE "m_fm.output(fmout.clear(), 0, 32767, fm_engine::ALL_CHANNELS);"
            "vgm::opl_output(m_fm, fmout.clear(), 0, peaks, fm_l, fm_r);" source "${source}")
        set(note "// libvgmplay: optional FM voice peaks before shared conversion.")
        file(CONFIGURE OUTPUT observed/ymfm_opl.h CONTENT "@note@\n@header@" @ONLY)
        configure_file(cores/opl_peaks.hpp observed/opl_peaks.hpp COPYONLY)
        set(opl_source "${CMAKE_CURRENT_BINARY_DIR}/observed/ymfm_opl.cpp")
        file(CONFIGURE OUTPUT "${opl_source}" CONTENT "@note@\n#include \"opl_peaks.hpp\"\n@source@" @ONLY)
    endif()
    target_sources(vgm_engine PRIVATE "${opl_source}"
        "${ymfm}/ymfm_adpcm.cpp" "${ymfm}/ymfm_pcm.cpp")
    if(VGM_CORE_OPLL)
        target_sources(vgm_engine PRIVATE cores/opll.cpp)
        target_compile_definitions(vgm_engine PRIVATE VGM_CORE_OPLL)
    endif()
endif()

if(VGM_CORE_YMFM AND (VGM_CORE_YAMAHA OR VGM_CORE_OPN2))
    read_ymfm(opn 5dc345397c00c86e8313ba682e502f6fa8a0bf9998b11d406659481087d233ec)
    if(VGM_CORE_OPN2)
        string(APPEND source [=[

// libvgmplay: provide the register methods used by the OPN2 peak observer in a separate translation unit.
template class ymfm::opn_registers_base<true>;
]=])
    endif()
endif()

if(VGM_CORE_YMFM AND VGM_CORE_YAMAHA)
    string(APPEND source [=[

// libvgmplay: allow the S98 OPNA adapter to latch key releases between FM clocks.
template bool ymfm::fm_operator<ymfm::opna_registers>::prepare();
]=])
    # libvgmplay: retain the FM contributions across held samples and expose
    # individual resampled SSG sums before the shared integer division.
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${ymfm}/ymfm_opn.h")
    file(READ "${ymfm}/ymfm_opn.h" header)
    string(SHA256 actual "${header}")
    if(NOT actual STREQUAL "1950990c3ea0c6d492a20f66a683a372a7367ef39f7830aa65b20a20d1bcbef5")
        message(FATAL_ERROR "Review changed ymfm OPN header before instrumenting")
    endif()
    string(REPLACE "ssg_resampler(ssg_engine &ssg);" [=[
    ssg_resampler(ssg_engine &ssg);
    // libvgmplay: last SSG sums and common divisor.
    int32_t sums[3]{};
    int32_t denominator = 1;]=] header "${header}")
    string(REPLACE "// mixing to one, apply" [=[// libvgmplay: preserve pre-mix contributions.
        sums[0] = sum0;
        sums[1] = sum1;
        sums[2] = sum2;
        denominator = divisor;
        // mixing to one, apply]=] source "${source}")
    string(REPLACE "fm_engine::output_data m_last_fm;" [=[// libvgmplay: split disjoint masks in the original addition order.
    int32_t held[fm_engine::CHANNELS][FM_OUTPUTS]{};
    void output_fm(uint32_t shift, uint32_t mask)
    {
        m_last_fm.clear();
        for (unsigned i = 0; i < fm_engine::CHANNELS; ++i)
        {
            auto before = m_last_fm;
            if (mask & (1u << i))
                m_fm.output(m_last_fm, shift, 32767, 1u << i);
            for (unsigned j = 0; j < FM_OUTPUTS; ++j)
                held[i][j] = m_last_fm.data[j] - before.data[j];
        }
    }
    fm_engine::output_data m_last_fm;]=] header "${header}")
    string(REGEX REPLACE "m_fm[.]output[(]m_last_fm[.]clear[(][)], ([01]), 32767, ([a-zA-Z_:]+)[)];"
        "output_fm(\\1, \\2);" source "${source}")
    file(CONFIGURE OUTPUT observed/ymfm_opn.h CONTENT "@header@" @ONLY)
    file(CONFIGURE OUTPUT observed/ymfm_opn.cpp CONTENT "@source@" @ONLY)
    target_include_directories(vgm_engine BEFORE PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/observed")
    target_sources(vgm_engine PRIVATE cores/yamaha.cpp cores/opm_pitch.cpp "${ymfm}/ymfm_opm.cpp"
        "${CMAKE_CURRENT_BINARY_DIR}/observed/ymfm_opn.cpp" "${ymfm}/ymfm_ssg.cpp")
    target_compile_definitions(vgm_engine PRIVATE VGM_CORE_YAMAHA)
elseif(VGM_CORE_YMFM AND VGM_CORE_OPN2)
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
        "${ymfm}/ymfm_opm.cpp" "${CMAKE_CURRENT_BINARY_DIR}/observed/ymfm_opn.cpp" "${ymfm}/ymfm_ssg.cpp"
        "${opl_source}" "${CMAKE_CURRENT_BINARY_DIR}/opn.cpp"
        "${ymfm}/ymfm_adpcm.cpp" "${ymfm}/ymfm_pcm.cpp"
        PROPERTIES COMPILE_DEFINITIONS _CRT_SECURE_NO_WARNINGS)
endif()
