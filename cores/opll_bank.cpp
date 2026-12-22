// SPDX-License-Identifier: MIT
#include "opll_voices.hpp"
#include <algorithm>
#include <zlib.h>

namespace vgm {
void OpllVoices::clear_bank() {
    ready = has_rhythm = false;
    std::fill_n(bank, sizeof(bank), 0);
}
bool OpllVoices::load_melody(const vgm_memory_v1& m, bool is_vrc7, bool custom) {
    if (ready || m.region_kind != VGM_REGION_ROM || m.region_id || m.address ||
        m.image_size != 120 || m.byte_count != 120)
        return false;
    const auto crc = crc32(0, m.bytes, 120);
    if (custom ? crc == (is_vrc7 ? 0x24f644dd : 0x939c2e88)
               : crc != (is_vrc7 ? 0x939c2e88 : 0x24f644dd))
        return false;
    std::copy_n(m.bytes, 120, bank + 8);
    ready = true;
    return true;
}
} // namespace vgm
