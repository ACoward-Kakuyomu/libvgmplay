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
set(nes_build "${CMAKE_CURRENT_BINARY_DIR}/nes_core.cpp")
file(CONFIGURE OUTPUT "${nes_build}" CONTENT
"// Modified by libvgmplay: DAC reset, mono mixing, exact timing and DMC supply tracking.
@nes_text@
bool vgm_nes_missing(void* p) { return static_cast<NativeNes*>(p)->apu.dmc.missing; }
" @ONLY)
target_sources(vgm_engine PRIVATE cores/nes.cpp "${nes_build}")
target_include_directories(vgm_engine PRIVATE "${nes_dir}")
target_compile_definitions(vgm_engine PRIVATE VGM_CORE_NES)
