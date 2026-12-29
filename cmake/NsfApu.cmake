# SPDX-License-Identifier: MIT
# Generate only the synchronous sound units. Do not include the native ABI,
# VGM sample clock or the immediate DMC reader.
set(nsf_source "${PROJECT_SOURCE_DIR}/third_party/tetorica/cores/tetorica-nes/nes_core.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${nsf_source}")
file(SHA256 "${nsf_source}" nsf_hash)
if(NOT nsf_hash STREQUAL "6658f4012eeac783ea72693b2284dd150dcb2e22a1f29859b83e1ae3d333f959")
    message(FATAL_ERROR "Unexpected NSF sound source revision")
endif()
file(READ "${nsf_source}" nsf_text)
function(nsf_section out begin end)
    string(FIND "${nsf_text}" "${begin}" start)
    string(FIND "${nsf_text}" "${end}" stop)
    if(start LESS 0 OR stop LESS_EQUAL start)
        message(FATAL_ERROR "Missing NSF sound section ${out}")
    endif()
    math(EXPR length "${stop}-${start}")
    string(SUBSTRING "${nsf_text}" ${start} ${length} part)
    set(${out} "${part}" PARENT_SCOPE)
endfunction()
nsf_section(notice "// Copyright" "#include")
nsf_section(units "  int32_t i32" "  struct Dmc {")
string(REPLACE "  int32_t " "  inline int32_t " units "${units}")
string(REPLACE "  struct Apu;" "" units "${units}")
string(REPLACE "if(enabled&&length>0)sample=randomBit*volume;" "sample=enabled&&length>0?randomBit*volume:0;" units "${units}")
string(REPLACE "period=(period&255)|((value&7)<<8);\n        if(enabled)length=LENGTH[(value&248)>>3];\n        envReset=true;"
    "period=(period&255)|((value&7)<<8);\n        if(enabled)length=LENGTH[(value&248)>>3];\n        counter=0; update(); envReset=true;" units "${units}")
nsf_section(fds "  struct Fds {" "  struct Apu {")
nsf_section(tables "    void tables()" "    void reset() {\n      square1=")
nsf_section(frame "    void quarter()" "    void accumulate()")
string(REPLACE "frameIrqActive=true;" "frameIrqActive=frameIrqEnabled;" frame "${frame}")
string(REPLACE "frameIrqClearPending=false;" "" frame "${frame}")
nsf_section(mix "    void accumulate()" "    void tick() {\n      if(frameIrqClearPending)")
string(REPLACE "shr(smpSquare1*128+smpSquare2*128,8)" "smpSquare1+smpSquare2" mix "${mix}")
string(REPLACE "shr(3*smpTriangle*128+shl(smpNoise,1)*128+smpDmc*128,8)" "3*smpTriangle+2*smpNoise+smpDmc" mix "${mix}")
string(REPLACE "      int sq=smpSquare1+smpSquare2;"
    "      levels={uint16_t(smpSquare1),uint16_t(smpSquare2),uint16_t(smpTriangle),uint16_t(smpNoise),uint16_t(smpDmc)};\n      int sq=smpSquare1+smpSquare2;" mix "${mix}")
if(NOT mix MATCHES "levels=")
    message(FATAL_ERROR "Missing NSF pre-mix voice inputs")
endif()
nsf_section(timers "      if(triangle.period>0)" "      advance();\n      accumulate();")
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/nsf_units.hpp" CONTENT
"// Modified by libvgmplay: isolated channels, pulse phase, noise gate,
// separate IRQ control and DMC, mono mix and external sample clock.
@notice@
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
namespace vgm::nsf {
@units@
// FDS audio unit extracted unchanged for synchronous NSF playback.
@fds@
}
" @ONLY)
file(CONFIGURE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/nsf_clocks.inc" CONTENT
"// Modified by libvgmplay for synchronous NSF playback and post-mute voice taps.
@notice@
@tables@
@frame@
@mix@
    void wave_tick() {
@timers@
    }
" @ONLY)
