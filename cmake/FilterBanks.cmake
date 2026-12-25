# SPDX-License-Identifier: MIT
# In an empty directory: cmake -DINPUT=/path/to/pinned/third_party -P /path/to/cmake/FilterBanks.cmake
cmake_minimum_required(VERSION 3.24)
set(ymfm "${INPUT}/ymfm/src")
set(emu "${INPUT}/emu2413")
function(read_ymfm name hash)
    set(path "${ymfm}/ymfm_${name}.cpp")
    file(READ "${path}" source)
    string(SHA256 actual "${source}")
    if(NOT actual STREQUAL hash)
        message(FATAL_ERROR "Review changed ymfm source before filtering ${path}")
    endif()
    set(source "${source}" PARENT_SCOPE)
endfunction()


    read_ymfm(opl 5385496aa4a12b7ffc422b367fcb62823cfcc406ffffbcf4b23888201d4c1adb)
    string(REGEX MATCH "uint8_t const ym2413::s_default_instruments[^}]*}" array "${source}")
    string(REGEX MATCHALL "0x[0-9A-Fa-f][0-9A-Fa-f]" values "${array}")
    list(LENGTH values count)
    if(NOT count EQUAL 144)
        message(FATAL_ERROR "Unexpected ymfm YM2413 instrument data")
    endif()
    string(REPLACE "${array}" "uint8_t const ym2413::s_default_instruments[144] = {}" source "${source}")
        file(READ "${emu}/emu2413.c" code)
        string(SHA256 actual "${code}")
        if(NOT actual STREQUAL "c8ce871802c4e3c4382560cb4ba18085f978ab6db4a79e6769b2b48a5431906d")
            message(FATAL_ERROR "Review changed emu2413 source before filtering")
        endif()

        # Replace the entire bank before compiling, including the unused VRC7 and YMF281B tables.
        string(FIND "${code}" "#define OPLL_TONE_NUM" start)
        string(FIND "${code}" "/* phase increment counter */" end)
        string(SUBSTRING "${code}" 0 ${start} prefix)
        string(SUBSTRING "${code}" ${end} -1 suffix)
        # Signed shifts and long-running AM phase in the original C11 code.
        string(REPLACE "((i & 0x8000) ? ~res : res) << 1" "((i & 0x8000) ? ~res : res) * 2" suffix "${suffix}")
        string(REPLACE "opll->lfo_am = am_table[" "opll->am_phase %= 64 * sizeof(am_table);\n  opll->lfo_am = am_table[" suffix "${suffix}")
        file(CONFIGURE OUTPUT emu2413.c CONTENT [=[@prefix@
#define OPLL_TONE_NUM 1
/* The adapter supplies the bank at instance creation. */
static const uint8_t default_inst[OPLL_TONE_NUM][19 * 8] = {{0}};
@suffix@]=] @ONLY NEWLINE_STYLE LF)
        # Omit unrelated variants. The adapter supplies the bank at runtime.
        string(FIND "${source}" "//  YM2423" start)
        string(FIND "${source}" "template class opl_registers_base<4>" end)
        string(SUBSTRING "${source}" 0 ${start} prefix)
        string(SUBSTRING "${source}" ${end} -1 suffix)
        string(APPEND prefix "\n// libvgmplay: emit the register maps used by Voice in another translation unit.\n")
        foreach(rev IN ITEMS 1 2 3)
            string(APPEND prefix "template void opl_registers_base<${rev}>::operator_map(opl_registers_base<${rev}>::operator_mapping &) const;\n")
        endforeach()
        file(CONFIGURE OUTPUT opl.cpp CONTENT "@prefix@\n@suffix@" @ONLY NEWLINE_STYLE LF)
foreach(unit IN ITEMS emu2413.c opl.cpp)
    file(READ "${unit}" data)
    string(REGEX REPLACE "[\r\n]+$" "" data "${data}")
    file(CONFIGURE OUTPUT "${unit}" CONTENT "@data@" @ONLY NEWLINE_STYLE LF)
endforeach()
