// SPDX-License-Identifier: MIT
#pragma once
#include "../format/nsf.hpp"
#include "machine.hpp"

namespace vgm {
Result<ProgramRender> start_nsf(const NsfImage&, uint32_t song, const Limits&);
}
