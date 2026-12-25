// SPDX-License-Identifier: BSD-3-Clause
// Adapted from MAME 0.289 src/devices/sound/multipcm.cpp and multipcm.h plus gew.cpp and gew.h.
// Copyright Miguel Angel Horna. See THIRD_PARTY_NOTICES.md.
#include "native.hpp"
#include <array>
#include <vector>
#include <cmath>
namespace vgm {
namespace {
struct MultiPcm {
    static constexpr uint32_t channels = 2, divider = 224;
    static constexpr vgm_chip_support_v1 support{VGM_CHIP_MULTI_PCM, 0,
                                                 VGM_CAP_REG8 | VGM_CAP_ROM | VGM_CAP_BANK | VGM_CAP_STEREO |
                                                     VGM_CAP_TIMING_SAMPLE};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       "mame.multipcm",
                                                       "MAME MultiPCM",
                                                       "1.2.0",
                                                       "f34f02505e32c1993c6a782b6814232cbfc74e36",
                                                       "BSD-3-Clause",
                                                       &support};
    static bool flags(uint64_t f) { return !f; }
    enum Stage { attack, decay1, decay2, release };
    struct Slot {
        uint8_t regs[8]{};
        unsigned start{}, end{}, loop{}, pos{}, step = 2048, phase[2]{};
        bool packed{}, playing{};
        uint64_t trigger{}, material{};
        int prev{}, tl{}, target{}, volume{}, sustain{}, rates[4]{};
        Stage stage{};
        std::array<uint8_t, 3> env{};
    };
    std::array<Slot, 28> slots;
    unsigned selected{}, reg{}, banks[2]{};
    bool banked{};
    std::vector<uint8_t> rom;
    unsigned clock{};
    void set_clock(unsigned hz) { clock = hz; }
    void reset() {
        rom.clear();
        slots = {};
        banks[0] = banks[1] = selected = reg = 0;
        banked = false;
    }
    bool memory(const vgm_memory_v1& m) {
        if (m.region_kind != VGM_REGION_ROM || m.region_id || m.image_size > UINT32_MAX)
            return false;
        const bool grow = m.image_size > rom.size();
        if (grow)
            rom.resize(size_t(m.image_size));
        if (m.byte_count || grow)
            for (auto& slot : slots)
                ++slot.material;
        if (m.byte_count)
            std::copy_n(m.bytes, size_t(m.byte_count), rom.data() + m.address);
        return true;
    }
    unsigned mapped(unsigned a) const {
        if (!banked)
            return a & 0x3fffff;
        a &= 0x1fffff;
        if (a < 0x100000)
            return a;
        unsigned size = banks[0] == banks[1] ? 0x100000 : 0x80000;
        unsigned base = banks[a < 0x180000 ? 1 : 0] << 16;
        return base - base % size + a % size;
    }
    static void trigger(Slot& s) {
        static constexpr double times[64] = {
            0,       0,       0,       0,       6222.95, 4978.37, 4148.66, 3556.01, 3111.47, 2489.21, 2074.33,
            1778.00, 1555.74, 1244.63, 1037.19, 889.02,  777.87,  622.31,  518.59,  444.54,  388.93,  311.16,
            259.32,  222.27,  194.47,  155.60,  129.66,  111.16,  97.23,   77.82,   64.85,   55.60,   48.62,
            38.91,   32.43,   27.80,   24.31,   19.46,   16.24,   13.92,   12.15,   9.75,    8.12,    6.98,
            6.08,    4.90,    4.08,    3.49,    3.04,    2.49,    2.13,    1.90,    1.72,    1.41,    1.18,
            1.04,    0.91,    0.73,    0.59,    0.50,    0.45,    0.45,    0.45,    0.45};
        int oct = s.regs[3] >> 4;
        int key = s.env[2] >> 4;
        int adjust = key == 15 ? 0 : ((oct >= 8 ? oct - 16 : oct) + key) * 2 + ((s.regs[3] >> 3) & 1);
        auto rate = [&](int val, bool rise = false) {
            int n = val == 0 ? 0 : val == 15 ? 63 : std::clamp(4 * val + adjust, 0, 63);
            if (n < 4)
                return 0;
            if (rise && n == 63)
                return 1024 << 16;
            return int(float(1024 << 16) / float(times[n] * 44.1 * (rise ? 1 : 14.32833)));
        };
        s.rates[attack] = rate(s.env[0] >> 4, true);
        s.rates[decay1] = rate(s.env[0] & 15);
        s.rates[decay2] = rate(s.env[1] & 15);
        s.rates[release] = rate(s.env[2] & 15);
        s.sustain = 15 - (s.env[1] >> 4);
        ++s.trigger;
        s.stage = attack;
        s.volume = s.prev = 0;
        s.pos = 0;
        s.playing = true;
        s.tl = s.target;
    }
    bool load(Slot& s) {
        unsigned base = 12u * (s.regs[1] + 256u * (s.regs[2] & 1));
        if (base + 12 > rom.size())
            return false;
        auto h = rom.data() + base;
        s.start = ((h[0] & 63) << 16) | (h[1] << 8) | h[2];
        s.packed = (h[0] & 64) != 0;
        s.loop = (h[3] << 8) | h[4];
        s.end = 65536u - ((h[5] << 8) | h[6]);
        s.env = {h[8], h[9], h[10]};
        s.regs[6] = h[7];
        s.regs[7] = h[11] & 15;
        if (s.loop >= s.end)
            return false;
        if (s.playing) {
            if (mapped(s.start) >= rom.size())
                return false;
            trigger(s);
        }
        return true;
    }
    bool write(const vgm_write_v1& w) {
        if (w.kind == VGM_WRITE_BANK) {
            if (!w.address || w.address > 3)
                return false;
            const auto before = std::array{banks[0], banks[1]};
            for (unsigned i = 0; i < 2; ++i)
                if (w.address & (1u << i))
                    banks[i] = w.value;
            if (!banked || before != std::array{banks[0], banks[1]})
                for (auto& slot : slots)
                    ++slot.material;
            banked = true;
            return true;
        }
        if (w.kind != VGM_WRITE_REG || w.port)
            return false;
        auto d = w.value;
        if (w.address == 1) {
            auto id = d & 31;
            if ((id & 7) == 7)
                return false;
            selected = id - id / 8;
            return true;
        }
        if (w.address == 2) {
            reg = std::min(d, 7u);
            return true;
        }
        if (w.address)
            return false;
        auto& s = slots[selected];
        s.regs[reg] = uint8_t(d);
        switch (reg) {
        case 1:
            return load(s);
        case 2:
        case 3: {
            unsigned oct = ((s.regs[3] >> 4) + 15) & 15;
            unsigned base = 4096 + 4 * (((s.regs[3] & 15) << 6) | (s.regs[2] >> 2));
            s.step = oct < 8 ? base << oct : base >> (16 - oct);
            break;
        }
        case 4:
            if (d & 128) {
                if (!s.end || mapped(s.start) >= rom.size())
                    return false;
                trigger(s);
            } else if ((s.env[2] & 15) == 15)
                s.playing = false;
            else
                s.stage = release;
            break;
        case 5:
            s.target = int(d >> 1) << 12;
            if (d & 1)
                s.tl = s.target;
            break;
        }
        return true;
    }
    static int envelope(Slot& s) {
        if (s.stage == attack) {
            s.volume += s.rates[attack];
            if (s.volume >= (1023 << 16)) {
                s.volume = 1023 << 16;
                s.stage = decay1;
            }
        } else {
            s.volume = std::max(0, s.volume - s.rates[s.stage]);
            if (s.stage == decay1 && (s.volume >> 22) <= s.sustain)
                s.stage = decay2;
            if (s.stage == release && !s.volume)
                s.playing = false;
        }
        static const auto gain = [] {
            std::array<int, 1024> table{};
            for (int i = 0; i < 1024; ++i)
                table[i] = int(4096 * std::pow(10.f, (float(i) / 1024 - 1) * 4.8f));
            return table;
        }();
        return gain[s.volume >> 16];
    }
    int lfo(Slot& s, unsigned which) {
        static constexpr float hz[]{.168f, 2.019f, 3.196f, 4.206f, 5.215f, 5.888f, 6.224f, 7.066f};
        static constexpr float cents[]{0, 3.378f, 5.065f, 6.750f, 10.114f, 20.170f, 40.180f, 79.307f};
        static constexpr float db[]{0, .4f, .8f, 1.5f, 3, 6, 12, 24};
        auto depth = s.regs[6 + which] & 7;
        if (!depth)
            return 4096;
        auto& phase = s.phase[which];
        phase += unsigned(hz[(s.regs[6] >> 3) & 7] * 65536 * divider / float(clock));
        int i = (phase >> 8) & 255;
        if (which) {
            int n = i < 128 ? 255 - 2 * i : 2 * i - 256;
            return int(256 * std::pow(10.f, -db[depth] * float(n) / 5120)) << 4;
        }
        int n = i < 64 ? 2 * i : i < 128 ? 255 - 2 * i : i < 192 ? 256 - 2 * i : 2 * i - 511;
        return int(256 * std::pow(2.f, cents[depth] * float(n) / 153600)) << 4;
    }
    unsigned voice_count() const { return 28; }
    vgm_voice_info_v1 voice_info(unsigned i) const {
        static constexpr const char* names[]{
            "PCM 1", "PCM 2", "PCM 3", "PCM 4",
            "PCM 5", "PCM 6", "PCM 7", "PCM 8",
            "PCM 9", "PCM 10", "PCM 11", "PCM 12",
            "PCM 13", "PCM 14", "PCM 15", "PCM 16",
            "PCM 17", "PCM 18", "PCM 19", "PCM 20",
            "PCM 21", "PCM 22", "PCM 23", "PCM 24",
            "PCM 25", "PCM 26", "PCM 27", "PCM 28"};
        return {sizeof(vgm_voice_info_v1), i, VGM_VOICE_PCM, 0, VGM_VOICE_INFO_STATE, names[i]};
    }
    void pcm_state(unsigned i, unsigned hz, vgm_pcm_voice_state_v1& s) const {
        const auto& slot = slots[i];
        auto& a = s.voice;
        a.valid_fields = VGM_VOICE_ACTIVE | VGM_VOICE_KEY_ON | VGM_VOICE_PAN | VGM_VOICE_LEVEL;
        a.active = slot.playing;
        a.key_on = (slot.regs[4] >> 7) & 1;
        a.level = slot.tl >> 12;
        const int p = slot.regs[0] >> 4;
        a.pan_mask = p == 8 ? 0 : p == 7 ? 2 : p == 9 ? 1 : 3;
        s.trigger = slot.trigger;
        s.material = slot.material;
        if (!slot.playing)
            return;
        a.valid_fields |= VGM_VOICE_POSITION;
        a.sample_position = slot.pos >> 12;
        s.format = slot.packed ? VGM_PCM_MULTIPCM_12 : VGM_PCM_SIGNED_8;
        s.valid_fields = VGM_PCM_SPEED | VGM_PCM_START | VGM_PCM_END | VGM_PCM_LOOP |
                         VGM_PCM_RANGE | VGM_PCM_COMPLETE;
        s.speed = double(hz) * slot.step / (4096. * divider);
        s.end = s.length = slot.end;
        s.loop = slot.loop;
    }
    int16_t decoded(const Slot& s, unsigned pos) const {
        if (!s.packed)
            return int16_t(int8_t(rom.at(mapped(s.start + pos))) * 256);
        auto addr = s.start + pos / 2 * 3;
        int mid = rom.at(mapped(addr + 1));
        return int16_t(rom.at(mapped(addr + (pos & 1 ? 2 : 0))) * 256 +
                       (pos & 1 ? mid & 240 : (mid & 15) * 16));
    }
    vgm_status copy_samples(unsigned i, unsigned pos, std::span<int16_t> out) const {
        const auto& s = slots[i];
        for (unsigned j = pos; j < pos + out.size(); ++j) {
            auto addr = s.start + (s.packed ? j / 2 * 3 : j);
            if (mapped(addr + (s.packed && (j & 1) ? 2 : 0)) >= rom.size() ||
                (s.packed && mapped(addr + 1) >= rom.size()))
                return VGM_UNSUPPORTED;
        }
        for (auto& value : out)
            value = decoded(s, pos++);
        return VGM_OK;
    }
    static constexpr unsigned peak_voices = 28;
    void sample(float* out, float (*peaks)[2] = nullptr) {
        static const auto pan = [] {
            std::array<std::array<int, 2>, 2048> table{};
            for (int i = 0; i < 2048; ++i) {
                int p = i >> 7;
                float gain = 1024 * std::pow(10.f, -.375f * float(i & 127) / 20);
                float side = p == 7 || p == 9 ? 0 : std::pow(10.f, -3.f * float(std::min(p, 16 - p)) / 20);
                if (p != 8)
                    table[i] = {int(gain * (p > 8 ? 1 : side)), int(gain * (p < 8 ? 1 : side))};
            }
            return table;
        }();
        int left = 0, right = 0;
        for (unsigned id = 0; id < peak_voices; ++id) {
            auto& s = slots[id];
            if (!s.playing)
                continue;
            auto pos = s.pos >> 12;
            int value = decoded(s, pos);
            int frac = s.pos & 4095;
            int pcm = (value * frac + s.prev * (4096 - frac)) >> 12;
            s.pos += unsigned(uint64_t(s.step) * lfo(s, 0) >> 12);
            if ((s.pos >> 12) != pos)
                s.prev = value;
            if (s.pos >= s.end * 4096)
                s.pos = s.loop * 4096 + (s.pos - s.end * 4096) % ((s.end - s.loop) * 4096);
            auto gains = pan[((s.regs[0] >> 4) << 7) | (s.tl >> 12)];
            if (s.tl > s.target)
                s.tl = std::max(s.target, s.tl - 152);
            else if (s.tl < s.target)
                s.tl = std::min(s.target, s.tl + 76);
            pcm = (pcm * lfo(s, 1)) >> 12;
            pcm = (pcm * envelope(s)) >> 10;
            const int l = (pcm * gains[0]) >> 12, r = (pcm * gains[1]) >> 12;
            left += l;
            right += r;
            if (peaks) {
                peaks[id][0] = std::max(peaks[id][0], std::abs(float(l)) / 32768);
                peaks[id][1] = std::max(peaks[id][1], std::abs(float(r)) / 32768);
            }
        }
        out[0] = float(left) / 32768;
        out[1] = float(right) / 32768;
    }
};
} // namespace
extern const vgm_get_plugin_api_fn multipcm_entry = Native<MultiPcm>::entry;
} // namespace vgm
