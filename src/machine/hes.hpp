// SPDX-License-Identifier: MIT
#pragma once
#include "../format/hes.hpp"
#include "machine.hpp"

namespace vgm {
// The validated image must outlive the machine, including restarts.
Result<std::unique_ptr<Machine>> start_hes(const HesImage&, uint32_t song, const Limits&);
}
