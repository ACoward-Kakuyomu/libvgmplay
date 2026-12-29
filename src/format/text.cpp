// SPDX-License-Identifier: MIT
#include "decoder.hpp"
#include "../../third_party/icu/s98_table.hpp"

namespace vgm {
bool decode_text(std::string_view bytes, bool utf8, std::string& out) {
    if (utf8) {
        if (!valid_utf8(bytes))
            return false;
        out.append(bytes);
        return true;
    }
    for (size_t i = 0; i < bytes.size();) {
        unsigned a = uint8_t(bytes[i++]);
        if (a < 128) {
            out.push_back(char(a));
        } else {
            if ((a >= 0x81 && a <= 0x9f) || (a >= 0xe0 && a <= 0xfc)) {
                if (i == bytes.size())
                    return false;
                unsigned b = uint8_t(bytes[i++]);
                if (b < 0x40 || b == 0x7f || b > 0xfc)
                    return false;
                unsigned row = a <= 0x9f ? a - 0x81 : a - 0xe0 + 31;
                a = 256 + row * 188 + b - 0x40 - (b > 0x7f);
            }
            if (!s98_table[a])
                return false;
            append_utf8(out, s98_table[a]);
        }
    }
    return true;
}

} // namespace vgm
