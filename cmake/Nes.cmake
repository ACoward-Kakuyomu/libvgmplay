# SPDX-License-Identifier: MIT
# Keep the audited upstream source intact.
set(nes_dir "${PROJECT_SOURCE_DIR}/third_party/tetorica/cores/tetorica-nes")
set(nes_source "${nes_dir}/nes_core.cpp")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${nes_source}")
file(SHA256 "${nes_source}" nes_hash)
if(NOT nes_hash STREQUAL "6658f4012eeac783ea72693b2284dd150dcb2e22a1f29859b83e1ae3d333f959")
    message(FATAL_ERROR "Unexpected Tetorica NES source revision")
endif()
file(READ "${nes_source}" nes_text)
string(REPLACE "#include <new>" "#include <new>\n#include <bitset>" nes_text "${nes_text}")
string(REPLACE "struct Dmc {" "struct Dmc {\n    std::bitset<65536> supplied;\n    bool missing=false;" nes_text "${nes_text}")
string(REPLACE "data=(*memory)[address&65535];"
    "if(!supplied[address&65535]) missing=true;\n      data=(*memory)[address&65535];" nes_text "${nes_text}")
string(REPLACE "if(size)std::memcpy(memory.data()+offset,bytes,size);"
    "if(size)std::memcpy(memory.data()+offset,bytes,size);\n    auto& supplied=static_cast<NativeNes*>(ptr)->apu.dmc.supplied;\n    for(uint32_t i=0;i<size;++i) supplied[offset+i]=true;" nes_text "${nes_text}")
string(REPLACE "i==0x10?0x10:0" "0" nes_text "${nes_text}")
string(REPLACE "shr(smpSquare1*128+smpSquare2*128,8)" "smpSquare1+smpSquare2" nes_text "${nes_text}")
string(REPLACE "shr(3*smpTriangle*128+shl(smpNoise,1)*128+smpDmc*128,8)"
    "3*smpTriangle+2*smpNoise+smpDmc" nes_text "${nes_text}")
string(REPLACE "std::floor(1024*clock/rate)" "clock" nes_text "${nes_text}")
string(REPLACE "sampleTimer+=1024" "sampleTimer+=static_cast<int>(rate)" nes_text "${nes_text}")
# Capture the same post-mute DAC inputs as the synchronous NSF mixer.
string(REPLACE "  struct Apu {" "  struct Apu {\n    std::array<int,5> voiceInputs{};" nes_text "${nes_text}")
string(REPLACE "      int sq=smpSquare1+smpSquare2;"
    "      voiceInputs={smpSquare1,smpSquare2,smpTriangle,smpNoise,smpDmc};\n      int sq=smpSquare1+smpSquare2;" nes_text "${nes_text}")
string(REPLACE "  struct NativeNes {" "  struct NativeNes {\n    double fdsInput=0;" nes_text "${nes_text}")
string(REPLACE "if(mute&32)extra=0;" "if(mute&32)extra=0;\n      fdsInput=extra;" nes_text "${nes_text}")
if(NOT nes_text MATCHES "voiceInputs=" OR NOT nes_text MATCHES "fdsInput=extra")
    message(FATAL_ERROR "Missing NES mixer observation point")
endif()
set(nes_build "${CMAKE_CURRENT_BINARY_DIR}/nes_core.cpp")
file(CONFIGURE OUTPUT "${nes_build}" CONTENT
"// Modified by libvgmplay: DAC reset, mono mixing, exact timing, DMC supply tracking and voice peak taps.
@nes_text@
bool vgm_nes_missing(void* p) { return static_cast<NativeNes*>(p)->apu.dmc.missing; }
void vgm_nes_peaks(void* p, float (*peaks)[1]) {
    const auto& core = *static_cast<NativeNes*>(p);
    const auto& inputs = core.apu.voiceInputs;
    for (unsigned i = 0; i < inputs.size(); ++i)
        peaks[i][0] = std::max(peaks[i][0], std::abs(float(inputs[i])) / (i == 2 ? 256.f : i == 4 ? 127.f*16 : 15.f*16));
    if (core.fdsEnabled)
        peaks[5][0] = std::max(peaks[5][0], float(std::abs(core.fdsInput)));
}
" @ONLY)
target_sources(vgm_engine PRIVATE cores/nes.cpp "${nes_build}")
target_include_directories(vgm_engine PRIVATE "${nes_dir}")
target_compile_definitions(vgm_engine PRIVATE VGM_CORE_NES)
