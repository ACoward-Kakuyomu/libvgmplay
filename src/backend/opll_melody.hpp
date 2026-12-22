// SPDX-License-Identifier: MIT
#pragma once
#include <vgm/types.hpp>
#include <string_view>

namespace vgm {
inline bool needs_opll_melody(ChipKey key, std::string_view id) {
    return key.id == ChipId::ym2413 && (id == "emu2413" || id == "ymfm.opll");
}
} // namespace vgm
