/* SPDX-License-Identifier: MIT */
#include <vgm/plugin_api.h>

#include <float.h>
#include <stddef.h>
#include "layout_v1.h"

_Static_assert(sizeof(float) == 4 && FLT_RADIX == 2 && FLT_MANT_DIG == 24 && FLT_MAX_EXP == 128,
               "ABI requires binary32");
_Static_assert(sizeof(vgm_time_v1) == 16 && offsetof(vgm_time_v1, frac) == 8, "time layout");
_Static_assert(sizeof(vgm_write_v1) == 32 && offsetof(vgm_write_v1, value) == 16, "write layout");
_Static_assert(sizeof(vgm_config_option_v1) == 24 && offsetof(vgm_config_option_v1, value) == 16,
               "option layout");
_Static_assert(sizeof(vgm_host_api_v1) == 16, "host API layout");
_Static_assert(sizeof(vgm_pcm_format_v1) == 88 && offsetof(vgm_pcm_format_v1, channel_roles) == 24,
               "PCM layout");

#if UINTPTR_MAX == UINT64_MAX
_Static_assert(sizeof(vgm_voice_api_v1) == 56 && offsetof(vgm_voice_api_v1, state) == 48, "Voice table");
_Static_assert(sizeof(vgm_voice_info_v1) == 32 && sizeof(vgm_voice_state_v1) == 64, "Voice records");
_Static_assert(_Alignof(vgm_time_v1) == 8 && _Alignof(vgm_plugin_api_v1) == 8, "64-bit alignment");
_Static_assert(sizeof(vgm_core_descriptor_v1) == 56 && offsetof(vgm_core_descriptor_v1, support) == 48,
               "descriptor layout");
_Static_assert(sizeof(vgm_chip_config_v1) == 48 && offsetof(vgm_chip_config_v1, options) == 32,
               "config layout");
_Static_assert(sizeof(vgm_memory_v1) == 48 && offsetof(vgm_memory_v1, bytes) == 40, "memory layout");
_Static_assert(offsetof(vgm_plugin_api_v1, query_extension) == 88 && sizeof(vgm_plugin_api_v1) == 96 && offsetof(vgm_plugin_api_v1, core_count) == 16 &&
               offsetof(vgm_plugin_api_v1, write_memory) == 80, "API prefix layout");
#endif

int main(void) { return 0; }
