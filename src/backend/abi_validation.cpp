// SPDX-License-Identifier: MIT
#include "abi_validation.hpp"

#include <algorithm>
#include <span>

namespace vgm::abi {

vgm_status validate_api(const vgm_plugin_api_v1* api) noexcept {
    if (!api || api->struct_size < sizeof(*api)) {
        return VGM_INVALID_ARGUMENT;
    }
    if (api->abi_major != VGM_ABI_MAJOR || api->abi_minor != VGM_ABI_MINOR) {
        return VGM_UNSUPPORTED;
    }
    if (api->reserved || !api->core_count || !api->describe || !api->create || !api->destroy ||
        !api->reset || !api->get_pcm_format || !api->advance_to || !api->write) {
        return VGM_INVALID_ARGUMENT;
    }
    return VGM_OK;
}

vgm_status validate_descriptor(const vgm_plugin_api_v1& api,
                               const vgm_core_descriptor_v1& descriptor) noexcept {
    if (descriptor.struct_size < sizeof(vgm_core_descriptor_v1) ||
        !descriptor.core_id || !*descriptor.core_id || !descriptor.display_name ||
        !*descriptor.display_name || !descriptor.version || !*descriptor.version ||
        !descriptor.upstream_revision || !descriptor.license_spdx || !*descriptor.license_spdx ||
        descriptor.support_count == 0 || !descriptor.support) {
        return VGM_INVALID_ARGUMENT;
    }
    constexpr auto memory = VGM_CAP_ROM | VGM_CAP_RAM | VGM_CAP_WAVETABLE;
    constexpr auto timing = VGM_CAP_TIMING_SAMPLE | VGM_CAP_TIMING_CYCLE;
    for (const auto& support : std::span(descriptor.support, descriptor.support_count)) {
        if (support.chip_id > VGM_CHIP_ICS2115) {
            return VGM_INVALID_ARGUMENT;
        }
        const auto precision = support.capabilities & timing;
        if (precision != VGM_CAP_TIMING_SAMPLE && precision != VGM_CAP_TIMING_CYCLE) {
            return VGM_INVALID_ARGUMENT;
        }
        if ((support.capabilities & memory) && !api.write_memory) {
            return VGM_INVALID_ARGUMENT;
        }
    }
    return VGM_OK;
}

vgm_status validate_pcm_format(const vgm_pcm_format_v1& format) noexcept {
    if (format.struct_size < sizeof(vgm_pcm_format_v1) || format.channels == 0 ||
        format.channels > VGM_MAX_CHANNELS || format.rate_num == 0 || format.rate_den == 0) {
        return VGM_INVALID_ARGUMENT;
    }
    for (const auto role : std::span(format.channel_roles, format.channels)) {
        if (role < VGM_OUTPUT_MONO || role > VGM_OUTPUT_AUX) {
            return VGM_UNSUPPORTED;
        }
    }
    return VGM_OK;
}

bool supports(const vgm_core_descriptor_v1& descriptor, const vgm_chip_config_v1& config) noexcept {
    if (config.required_caps & ~VGM_CAP_V1_0_MASK) {
        return false;
    }
    return std::ranges::any_of(std::span(descriptor.support, descriptor.support_count),
                              [&config](const vgm_chip_support_v1& item) {
        return item.chip_id == config.chip_id && item.variant == config.variant &&
               (item.capabilities & config.required_caps) == config.required_caps;
    });
}

}
