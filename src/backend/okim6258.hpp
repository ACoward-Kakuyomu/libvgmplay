// SPDX-License-Identifier: MIT
#pragma once
namespace vgm {
struct Core;
// Internal to the renderer. Never change the SDK flags or configure a foreign instance.
enum class Oki6258Wait { none, direct, stream };
bool enable_okim6258_wait(Core& core, Oki6258Wait mode);
} // namespace vgm
