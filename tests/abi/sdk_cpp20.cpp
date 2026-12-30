// SPDX-License-Identifier: MIT
#include <vgm/plugin_api.h>

#include <cstddef>
#include "layout_v1.h"
#include <limits>
#include <type_traits>

template <class... T> constexpr bool abi_types =
    ((std::is_standard_layout_v<T> && std::is_trivially_copyable_v<T>) && ...);
static_assert(abi_types<vgm_player_api_v1, vgm_player_volume, vgm_player_pitch, vgm_player_sample_key,
                        vgm_player_pcm_state, vgm_player_pcm_definition, vgm_player_pcm_pitch,
                        vgm_player_pcm_api_v1, vgm_player_format_info, vgm_player_program_options,
                        vgm_player_program_info, vgm_player_resource, vgm_player_catalog, vgm_player_song,
                        vgm_player_song_api_v1, vgm_playlist_entry, vgm_playlist_diagnostic, vgm_player_nsf_mix>);
static_assert(abi_types<vgm_peak_info_v1, vgm_voice_peak_v1, vgm_peak_api_v1, vgm_player_peak_api_v1>);
static_assert(std::numeric_limits<float>::is_iec559 && sizeof(float) == 4);
static_assert(std::is_standard_layout_v<vgm_plugin_api_v1> && std::is_trivially_copyable_v<vgm_plugin_api_v1>);
static_assert(std::is_standard_layout_v<vgm_core_descriptor_v1>);
static_assert(std::is_same_v<decltype(&vgm_get_plugin_api), vgm_get_plugin_api_fn>);
static_assert(sizeof(vgm_time_v1) == 16 && offsetof(vgm_time_v1, frac) == 8);
static_assert(sizeof(vgm_write_v1) == 32 && offsetof(vgm_write_v1, value) == 16);
static_assert(sizeof(vgm_config_option_v1) == 24 && offsetof(vgm_config_option_v1, value) == 16);
static_assert(sizeof(vgm_host_api_v1) == 16 && sizeof(vgm_pcm_format_v1) == 88);
#if UINTPTR_MAX == UINT64_MAX
static_assert(sizeof(vgm_voice_api_v1) == 56 && offsetof(vgm_voice_api_v1, state) == 48);
static_assert(sizeof(vgm_voice_info_v1) == 32 && sizeof(vgm_voice_state_v1) == 64);
static_assert(alignof(vgm_plugin_api_v1) == 8 && alignof(vgm_time_v1) == 8);
static_assert(sizeof(vgm_core_descriptor_v1) == 56 && offsetof(vgm_core_descriptor_v1, support) == 48);
static_assert(sizeof(vgm_chip_config_v1) == 48 && offsetof(vgm_chip_config_v1, options) == 32);
static_assert(sizeof(vgm_memory_v1) == 48 && offsetof(vgm_memory_v1, bytes) == 40);
static_assert(offsetof(vgm_plugin_api_v1, query_extension) == 88 && sizeof(vgm_plugin_api_v1) == 96 && offsetof(vgm_plugin_api_v1, core_count) == 16);
static_assert(offsetof(vgm_plugin_api_v1, write_memory) == 80);
#endif

int main() {}
