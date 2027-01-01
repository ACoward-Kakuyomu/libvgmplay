// SPDX-License-Identifier: MIT
#pragma once
#include "machine.hpp"
#include "../format/zmd.hpp"

namespace vgm {
Result<std::unique_ptr<Machine>> start_zmd2(const ZmdImage&, const Limits&, bool scan = false);
}
