// SPDX-License-Identifier: MIT
#pragma once
#include <vgm/format.hpp>
#include <map>

namespace vgm {
struct ZmdSample { size_t offset, length; };
using ZmdBank = std::map<unsigned,ZmdSample>;
// External ZPD has a signature. Embedded banks begin after it, with type from 28h.
Result<ZmdBank> read_zpd(std::span<const uint8_t>, int type=-1);
}
