// SPDX-License-Identifier: BSD-3-Clause
// Adapted from MAME 0.289 src/devices/sound/rf5c68.cpp and rf5c68.h.
// Copyright Olivier Galibert, Aaron Giles. See THIRD_PARTY_NOTICES.md.
#include "native.hpp"
#include <array>

namespace vgm {
namespace {
template <uint32_t Id> struct Ricoh {
    static constexpr bool coarse = Id == VGM_CHIP_RF5C68;
    static constexpr uint32_t channels = 2, divider = 384;
    static constexpr vgm_chip_support_v1 support{
        Id, 0, VGM_CAP_REG8 | VGM_CAP_MMIO | VGM_CAP_RAM | VGM_CAP_STEREO | VGM_CAP_TIMING_SAMPLE};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       coarse ? "mame.rf5c68" : "mame.rf5c164",
                                                       coarse ? "MAME RF5C68" : "MAME RF5C164",
                                                       "1.2.0",
                                                       "f34f02505e32c1993c6a782b6814232cbfc74e36",
                                                       "BSD-3-Clause",
                                                       &support};
    static bool flags(uint64_t v) { return !v; }
    struct Voice {
        uint32_t position{}, step{}, loop{}, start{}, volume{}, pan{};
        bool active{};
        uint32_t origin{};
        uint64_t trigger{};
    };
    std::array<Voice, 8> voices{};
    std::array<uint8_t, 65536> ram{};
    uint32_t selected{}, bank{};
    bool enabled{};
    uint64_t material{};
    void reset() {
        ram.fill(0);
        material = 0;
        voices.fill({});
        selected = bank = 0;
        enabled = false;
    }
    bool memory(const vgm_memory_v1& m) {
        if (m.region_kind != VGM_REGION_RAM || m.region_id)
            return false;
        const auto first = bank | m.address;
        if (first > ram.size() || m.byte_count > ram.size() - first)
            return false;
        if (m.byte_count) {
            std::copy_n(m.bytes, size_t(m.byte_count), ram.data() + first);
            ++material;
        }
        return true;
    }
    bool write(const vgm_write_v1& w) {
        if (w.port)
            return false;
        auto data = w.value;
        if (w.kind == VGM_WRITE_MMIO) {
            ++material;
            ram[bank | w.address] = uint8_t(data);
            return true;
        }
        if (w.kind != VGM_WRITE_REG)
            return false;
        auto& v = voices[selected];
        switch (w.address) {
        case 0:
            v.volume = data;
            break;
        case 1:
            v.pan = data;
            break;
        case 2:
            v.step = (v.step & 0xff00) | data;
            break;
        case 3:
            v.step = (v.step & 255) | (data << 8);
            break;
        case 4:
            v.loop = (v.loop & 0xff00) | data;
            break;
        case 5:
            v.loop = (v.loop & 255) | (data << 8);
            break;
        case 6:
            v.start = data << 19;
            if (!v.active)
                v.position = v.start;
            break;
        case 7:
            enabled = (data & 128) != 0;
            if (data & 64)
                selected = data & 7;
            else
                bank = (data & 15) << 12;
            break;
        case 8:
            for (auto& voice : voices) {
                if (!voice.active && !(data & 1)) {
                    voice.origin = voice.position >> 11;
                    ++voice.trigger;
                }
                voice.active = !(data & 1);
                if (!voice.active)
                    voice.position = voice.start;
                data >>= 1;
            }
            break;
        default:
            return false;
        }
        return true;
    }
    unsigned voice_count() const { return 8; }
    vgm_voice_info_v1 voice_info(unsigned i) const {
        static constexpr const char* names[]{
            "PCM 1", "PCM 2", "PCM 3", "PCM 4",
            "PCM 5", "PCM 6", "PCM 7", "PCM 8"};
        return {sizeof(vgm_voice_info_v1), i, VGM_VOICE_PCM, 0, VGM_VOICE_INFO_STATE, names[i]};
    }
    void pcm_state(unsigned i, unsigned hz, vgm_pcm_voice_state_v1& s) const {
        const auto& v = voices[i];
        auto& a = s.voice;
        a.valid_fields = VGM_VOICE_ACTIVE | VGM_VOICE_KEY_ON | VGM_VOICE_LEVEL | VGM_VOICE_PAN;
        a.active = enabled && v.active;
        a.key_on = v.active;
        a.level = v.volume;
        a.pan_mask = (v.pan & 15 ? 1u : 0u) | (v.pan & 240 ? 2u : 0u);
        s.trigger = v.trigger;
        s.material = material;
        if (!v.active)
            return;
        a.valid_fields |= VGM_VOICE_POSITION;
        a.sample_position = (v.position >> 11) & 65535;
        s.valid_fields = VGM_PCM_SPEED | VGM_PCM_START | VGM_PCM_LOOP | VGM_PCM_RANGE;
        s.speed = double(hz) * v.step / (2048. * divider);
        s.format = VGM_PCM_RF_SIGN_MAGNITUDE;
        s.start = s.origin = v.origin;
        s.loop = v.loop;
    }
    vgm_status copy_samples(unsigned, unsigned pos, std::span<int16_t> out) const {
        for (unsigned j = 0; j < out.size(); ++j)
            if (ram[(pos + j) & 65535] == 255)
                return VGM_UNSUPPORTED;
        for (auto& value : out) {
            auto b = ram[pos++ & 65535];
            value = int16_t((b & 127) * (b & 128 ? 256 : -256));
        }
        return VGM_OK;
    }
    static constexpr unsigned peak_voices = 8;
    void sample(float* out, float (*peaks)[2] = nullptr) {
        int mix[2]{};
        if (enabled)
            for (unsigned id = 0; id < peak_voices; ++id) {
                auto& v = voices[id];
                if (!v.active)
                    continue;
                auto b = ram[(v.position >> 11) & 65535];
                if (b == 255) {
                    v.position = v.loop << 11;
                    b = ram[v.loop];
                    if (b == 255)
                        continue;
                }
                v.position += v.step;
                for (unsigned i = 0; i < 2; ++i) {
                    int level = int(((b & 127) * v.volume * ((v.pan >> (4 * i)) & 15)) >> 5);
                    mix[i] += b & 128 ? level : -level;
                    if (peaks)
                        peaks[id][i] = std::max(peaks[id][i], float(level) / 32768);
                }
            }
        for (unsigned i = 0; i < 2; ++i) {
            if constexpr (coarse)
                mix[i] &= ~63;
            out[i] = float(std::clamp(mix[i], -32768, 32767)) / 32768.f;
        }
    }
};
} // namespace
#ifdef VGM_CORE_RF5C68
extern const vgm_get_plugin_api_fn rf5c68_entry = Native<Ricoh<VGM_CHIP_RF5C68>>::entry;
#endif
#ifdef VGM_CORE_RF5C164
extern const vgm_get_plugin_api_fn rf5c164_entry = Native<Ricoh<VGM_CHIP_RF5C164>>::entry;
#endif
} // namespace vgm
