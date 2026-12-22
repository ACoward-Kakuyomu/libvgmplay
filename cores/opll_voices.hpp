// SPDX-License-Identifier: MIT
#pragma once
#include <vgm/plugin_api.h>
namespace vgm {
struct OpllVoices {
    bool ready{}, has_rhythm{}, vrc7{};
    void clear_bank();
    bool load_melody(const vgm_memory_v1& m, bool is_vrc7, bool custom);
    uint8_t bank[19 * 8]{}; // user slot, 15 melodies, 3 rhythm patches
    unsigned muted{};
    unsigned voice_count() const { return 9; }
    void apply_mute(unsigned bits) { muted = bits; }
    vgm_voice_info_v1 voice_info(unsigned id) const {
        static constexpr const char* names[]{"FM 1",      "FM 2",           "FM 3",
                                             "FM 4",      "FM 5",           "FM 6",
                                             "FM 7 / BD", "FM 8 / HH + SD", "FM 9 / TOM + CYM"};
        return {sizeof(vgm_voice_info_v1),
                id,
                VGM_VOICE_FM,
                0,
                VGM_VOICE_INFO_MUTE | VGM_VOICE_INFO_STATE,
                names[id]};
    }
    static void describe_opll(unsigned id, unsigned rhythm, unsigned lo, unsigned hi, unsigned patch,
                              unsigned clock, vgm_voice_state_v1& s) {
        s.valid_fields = VGM_VOICE_KEY_ON;
        if ((rhythm & 32) && id >= 6) {
            s.kind = VGM_VOICE_RHYTHM;
            constexpr unsigned masks[]{16, 9, 6};
            s.key_on = (rhythm & masks[id - 6]) != 0;
        } else {
            s.key_on = (hi >> 4) & 1;
            s.instrument = patch >> 4;
            s.level = patch & 15;
            s.frequency_hz = double(clock) * ((lo | ((hi & 1) << 8)) << ((hi >> 1) & 7)) / (72 * 524288);
            s.valid_fields |= VGM_VOICE_INSTRUMENT | VGM_VOICE_LEVEL | VGM_VOICE_FREQUENCY;
        }
    }
};
} // namespace vgm
