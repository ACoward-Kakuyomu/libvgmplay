// SPDX-License-Identifier: MIT
#pragma once
namespace vgm {
struct Core;
// Internal to the renderer. Never change the SDK flags or configure a foreign instance.
bool enable_okim6258_wait(Core& core);
} // namespace vgm
