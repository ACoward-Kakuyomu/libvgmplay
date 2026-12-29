// SPDX-License-Identifier: MIT
#pragma once
#include "../machine.hpp"
#include "../../format/spc.hpp"

namespace vgm {
Result<ProgramRender> start_spc(const SpcImage&, const Limits&);
}
