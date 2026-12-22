// SPDX-License-Identifier: MIT
#pragma once

#include <vgm/plugin_api.h>

namespace vgm::abi {

[[nodiscard]] vgm_status validate_api(const vgm_plugin_api_v1* api) noexcept;
[[nodiscard]] vgm_status validate_descriptor(
    const vgm_plugin_api_v1& api, const vgm_core_descriptor_v1& descriptor) noexcept;
[[nodiscard]] vgm_status validate_pcm_format(const vgm_pcm_format_v1& format) noexcept;
[[nodiscard]] bool supports(const vgm_core_descriptor_v1& descriptor,
                            const vgm_chip_config_v1& config) noexcept;

}
