// SPDX-License-Identifier: MIT
#pragma once
#include "kss_memory.hpp"
#include "machine.hpp"

namespace vgm {
// Borrows the validated image until destruction, including across restart.
Result<std::unique_ptr<Machine>> start_kss(const KssImage&, uint32_t song, const Limits&);
}
