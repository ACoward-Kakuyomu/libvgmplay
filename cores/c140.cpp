// SPDX-License-Identifier: BSD-3-Clause
// MAME 0.289 c140.cpp / c140.h; compressed C140 only from 0.219.
// Copyright R. Belmont. See THIRD_PARTY_NOTICES.md.
#include "namco_mulaw.hpp"
#include "native.hpp"
#include <vector>
namespace vgm {
namespace {
struct C140 {
    static constexpr unsigned channels = 2;
    static constexpr auto caps =
        VGM_CAP_REG8 | VGM_CAP_BANK | VGM_CAP_ROM | VGM_CAP_STEREO | VGM_CAP_TIMING_SAMPLE;
    static constexpr vgm_chip_support_v1 support{VGM_CHIP_C140, 0, caps};
    static constexpr vgm_chip_support_v1 variants[]{
        support, {VGM_CHIP_C140, 1, caps}, {VGM_CHIP_C140, 2, caps}};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       3,
                                                       "mame.c140",
                                                       "MAME C140 / ASIC219",
                                                       "1.2.0",
                                                       "f34f02505e32c1993c6a782b6814232cbfc74e36",
                                                       "BSD-3-Clause",
                                                       variants};
    static bool flags(uint64_t v) { return !v; }
    struct Voice {
        unsigned start{}, position{}, end{}, loop{}, bank{}, phase{}, mode{};
        int previous{}, value{};
        bool active{};
    };
    std::array<Voice, 24> voices{};
    std::array<uint64_t, 24> triggers{}, materials{};
    static constexpr unsigned groups[]{0x1f7, 0x1f1, 0x1f3, 0x1f5};
    std::array<uint8_t, 512> regs{};
    std::vector<uint8_t> rom;
    unsigned board{}, divider{}, noise{};
    bool asic{};
    bool configure(uint32_t variant, uint64_t) {
        board = variant;
        asic = variant == VGM_VARIANT_ASIC219;
        return true;
    }
    void set_clock(uint32_t hz) {
        if (hz == 8000000)
            divider = asic ? 187u : 374u;
        else if ((!asic && hz == 12288000) || (asic && hz == 25401600))
            divider = 576;
        else
            divider = 1;
    }
    void reset() {
        voices = {};
        regs = {};
        triggers = {};
        materials = {};
        rom.clear();
        noise = 0x1234;
    }
    bool memory(const vgm_memory_v1& m) {
        if (m.region_kind != VGM_REGION_ROM || m.region_id || m.image_size > 0x2000000)
            return false;
        const bool grow = m.image_size > rom.size();
        if (grow)
            rom.resize(size_t(m.image_size));
        if (m.byte_count || grow)
            for (auto& generation : materials)
                ++generation;
        if (m.byte_count)
            std::copy_n(m.bytes, size_t(m.byte_count), rom.data() + m.address);
        return true;
    }
    bool write(const vgm_write_v1& w) {
        if (w.kind != VGM_WRITE_REG || w.port || w.address >= 512)
            return false;
        unsigned a = w.address;
        if (asic && a >= 0x1f8 && (a & 1))
            a -= 8;
        if (asic && ((regs[a] ^ w.value) & 3))
            for (unsigned g = 0; g < 4; ++g)
                if (a == groups[g])
                    for (unsigned i = 4 * g; i < 4 * g + 4; ++i)
                        ++materials[i];
        regs[a] = uint8_t(w.value);
        if ((a & 15) != 5 || a >= (asic ? 256u : 384u))
            return true;
        auto& v = voices[a / 16];
        bool key = (w.value & 128) || (!asic && (w.value & 64) && v.active);
        v = {};
        if (key) {
            auto addr = [&](unsigned n) { return (regs[n] * 256u + regs[n + 1]) * (asic ? 2u : 1u); };
            v.active = true;
            v.mode = w.value;
            v.bank = regs[a - 1] * 65536u;
            ++triggers[a / 16];
            v.start = v.position = addr(a + 1);
            v.end = addr(a + 3);
            v.loop = addr(a + 5);
        }
        return true;
    }
    unsigned mapped(unsigned i, unsigned position) const {
        unsigned addr = voices[i].bank + position;
        if (asic) {
            addr += (regs[groups[i / 4]] & 3u) * 0x20000;
            return addr ^ 1u; // Little-endian VGM word pairs on a big-endian device.
        }
        unsigned high = board == VGM_VARIANT_C140_SYSTEM21 ? (addr & 0x300000) >> 1 : (addr & 0x200000) >> 2;
        return high | (addr & 0x7ffff);
    }
    int decode(const Voice& v, uint8_t code) const {
        if (asic)
            return (v.mode & 1) ? namco_mulaw[code] >> 5 : int8_t(code) * 8;
        if (!(v.mode & 8))
            return int8_t(code) * 16;
        // MAME 0.219 segment base = sum of preceding segment widths. Scale 13 to 12 bits.
        int scale = 1 << (code & 7), base = 16 * (scale - 1), mantissa = int8_t(code) >> 3;
        return (mantissa * scale + (mantissa < 0 ? -base : base)) >> 1;
    }
    unsigned voice_count() const { return asic ? 16u : 24u; }
    vgm_voice_info_v1 voice_info(unsigned i) const {
        static constexpr const char* names[]{
            "PCM 1", "PCM 2", "PCM 3", "PCM 4",
            "PCM 5", "PCM 6", "PCM 7", "PCM 8",
            "PCM 9", "PCM 10", "PCM 11", "PCM 12",
            "PCM 13", "PCM 14", "PCM 15", "PCM 16",
            "PCM 17", "PCM 18", "PCM 19", "PCM 20",
            "PCM 21", "PCM 22", "PCM 23", "PCM 24"};
        return {sizeof(vgm_voice_info_v1), i, VGM_VOICE_PCM, 0, VGM_VOICE_INFO_STATE, names[i]};
    }
    void pcm_state(unsigned i, unsigned hz, vgm_pcm_voice_state_v1& s) const {
        const auto& v = voices[i];
        const auto* r = regs.data() + 16 * i;
        auto& a = s.voice;
        a.valid_fields = VGM_VOICE_ACTIVE | VGM_VOICE_PAN | VGM_VOICE_LEVEL;
        a.pan_mask = (r[1] ? 1u : 0u) | (r[0] ? 2u : 0u);
        a.level = std::max(r[0], r[1]);
        const unsigned freq = r[2] * 256u + r[3];
        a.active = v.active && freq;
        s.trigger = triggers[i];
        s.material = materials[i];
        if (!v.active)
            return;
        if (asic && (v.mode & 4)) {
            a.kind = VGM_VOICE_NOISE;
            return;
        }
        a.valid_fields |= VGM_VOICE_POSITION;
        a.sample_position = v.position;
        s.valid_fields = VGM_PCM_SPEED | VGM_PCM_START | VGM_PCM_END;
        s.speed = double(hz) * freq / (32768. * divider);
        s.start = s.origin = v.start;
        s.end = v.end;
        s.format = asic ? (v.mode & 1 ? VGM_PCM_ASIC219_MULAW : VGM_PCM_SIGNED_8)
                        : (v.mode & 8 ? VGM_PCM_C140_COMPRESSED : VGM_PCM_SIGNED_8);
        if (v.mode & 16) {
            s.valid_fields |= VGM_PCM_LOOP;
            s.loop = v.loop;
            s.origin = std::min(s.start, s.loop);
            if (s.loop >= s.end)
                return;
        }
        if (s.start < s.end) {
            s.length = s.end - s.origin;
            s.valid_fields |= VGM_PCM_RANGE | VGM_PCM_COMPLETE;
        }
    }
    vgm_status copy_samples(unsigned i, unsigned pos, std::span<int16_t> out) const {
        const auto& v = voices[i];
        for (unsigned j = 0; j < out.size(); ++j)
            if (mapped(i, pos + j) >= rom.size())
                return VGM_UNSUPPORTED;
        for (auto& sample : out) {
            auto code = rom[mapped(i, pos++)];
            sample = int16_t(v.mode & (asic ? 1 : 8) ? decode(v, code) : int8_t(code) * 256);
        }
        return VGM_OK;
    }
    static constexpr unsigned peak_voices = 24;
    void sample(float* out, float (*peaks)[2] = nullptr) {
        int left = 0, right = 0;
        for (unsigned i = 0; i < (asic ? 16u : 24u); ++i) {
            auto& v = voices[i];
            unsigned a = i * 16;
            unsigned freq = regs[a + 2] * 256u + regs[a + 3];
            if (!v.active || !freq)
                continue;
            bool random = asic && (v.mode & 4);
            v.phase += freq * 2;
            unsigned count = v.phase >> 16;
            v.phase &= 65535;
            v.position += count;
            if (v.position >= v.end) {
                if ((v.mode & 16) || random)
                    v.position = v.loop;
                else {
                    v.active = false;
                    continue;
                }
            }
            if (count) {
                v.previous = v.value;
                if (random) {
                    noise = (noise >> 1) ^ ((noise & 1) ? 0xfff6u : 0u);
                    v.value = int16_t(noise);
                } else
                    v.value = decode(v, rom.at(mapped(i, v.position)));
                if (asic && (v.mode & 64))
                    v.value = -v.value;
            }
            int dt = v.previous + int((int64_t(v.value - v.previous) * v.phase) >> 16);
            unsigned shift = random ? 13u : asic ? 8u : 9u;
            const int l = ((asic && (v.mode & 8) ? -dt : dt) * (regs[a + 1] * 32 / 24)) >> shift;
            const int r = (dt * (regs[a] * 32 / 24)) >> shift;
            left += l;
            right += r;
            if (peaks) {
                peaks[i][0] = std::max(peaks[i][0], std::abs(float(l)) / 4096);
                peaks[i][1] = std::max(peaks[i][1], std::abs(float(r)) / 4096);
            }
        }
        out[0] = float(std::clamp(left, -4096, 4095)) / 4096;
        out[1] = float(std::clamp(right, -4096, 4095)) / 4096;
    }
};
} // namespace
extern const vgm_get_plugin_api_fn c140_entry = Native<C140>::entry;
} // namespace vgm
