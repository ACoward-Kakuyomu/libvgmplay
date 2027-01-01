// SPDX-License-Identifier: MIT
#pragma once
#include "machine.hpp"
#include "../format/zmd3.hpp"

namespace vgm {
Result<std::unique_ptr<Machine>> start_zmd3(const Zmd3Image&,const Limits&, bool scan = false);
}
