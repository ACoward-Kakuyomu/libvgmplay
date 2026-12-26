// SPDX-License-Identifier: BSD-3-Clause
// Adapted from MAME 0.289 okim6258, okim6295 and okiadpcm (.cpp/.h).
// Copyright Barry Rodewald, Mirko Buffoni, Aaron Giles and Andrew Gardner.
// See THIRD_PARTY_NOTICES.md.
#include "native.hpp"
#include "oki_adpcm.hpp"
#include "../src/backend/okim6258.hpp"
#include <vgm/registry.hpp>
#include <array>
#include <vector>

namespace vgm {
namespace {
// Count fractions of one ADPCM step using the LCM of the selectable divisors.
template <unsigned Units> struct OkiClock {
    static constexpr unsigned fixed_rate = 176400, divider = 1;
    static constexpr uint64_t period = uint64_t(fixed_rate) * Units;
    uint32_t initial_clock{}, hz{}, pending{}, setting{}, initial_setting{};
    uint64_t phase{};
    bool configure(uint32_t, uint64_t flags) {
        initial_setting = unsigned(flags);
        return true;
    }
    void reset_clock() {
        pending = hz = initial_clock;
        setting = initial_setting;
        phase = period;
    }
    bool clock_write(const vgm_write_v1& w) {
        if (w.kind == VGM_WRITE_CLOCK) {
            pending = hz = w.value;
            return true;
        }
        if (w.kind != VGM_WRITE_REG || w.address < 8 || w.address > 11)
            return false;
        auto shift = 8 * (w.address - 8);
        pending = (pending & ~(255u << shift)) | (w.value << shift);
        if (w.address == 11) {
            if (!pending)
                return false;
            hz = pending;
        }
        return true;
    }
    unsigned ticks(unsigned divisor) {
        unsigned count = unsigned(phase / period);
        phase = phase % period + uint64_t(hz) * (Units / divisor);
        return count;
    }
};
#ifdef VGM_CORE_OKIM6258
struct Oki58 : OkiClock<3072> {
    static constexpr unsigned channels = 2;
    static constexpr vgm_chip_support_v1 support{
        VGM_CHIP_OKIM6258, 0, VGM_CAP_REG8 | VGM_CAP_RUNTIME_CLOCK | VGM_CAP_STEREO | VGM_CAP_TIMING_SAMPLE};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       "mame.okim6258",
                                                       "MAME OKIM6258",
                                                       "1.2.1",
                                                       "f34f02505e32c1993c6a782b6814232cbfc74e36",
                                                       "BSD-3-Clause",
                                                       &support};
    static bool flags(uint64_t f) { return !(f & ~uint64_t{15}); }
    Oki6258Wait wait_mode{};
    // ceil(176400 * 2 * divisor / 8000000) native frames per byte.
    static constexpr unsigned byte_frames[]{46, 34, 23, 23};
    bool playing{}, fresh{};
    unsigned wait_left{};
    int held{};
    unsigned latch{}, current_byte{}, shift{}, pan{};
    OkiAdpcm decoder;
    void reset() {
        reset_clock();
        playing = false;
        fresh = false;
        wait_left = 0;
        latch = current_byte = shift = pan = 0;
        decoder = {-2, 0};
    }
    bool memory(const vgm_memory_v1&) { return false; }
    bool write(const vgm_write_v1& w) {
        if (w.port)
            return false;
        if (w.kind != VGM_WRITE_REG)
            return clock_write(w);
        switch (w.address) {
        case 0:
            if (w.value & 1) {
                wait_left = 0;
                playing = false;
                return true;
            }
            if (w.value & 4)
                return false;
            if (!playing && (w.value & 2)) {
                decoder = {-2, 0};
                held = 0;
                shift = 0;
                if (wait_mode == Oki6258Wait::stream) {
                    fresh = false;
                    wait_left = 3 * byte_frames[setting & 3];
                }
            }
            playing = (w.value & 2) != 0;
            if (!playing)
                wait_left = 0;
            return true;
        case 1:
            latch = w.value;
            fresh = true;
            return true;
        case 2:
            pan = w.value;
            return true;
        case 12:
            if (w.value > 3)
                return false;
            setting = (setting & 8) | w.value;
            return true;
        default:
            return clock_write(w);
        }
    }
    static constexpr unsigned peak_voices = 1;
    void sample(float* out, float (*peaks)[2] = nullptr) {
        static constexpr unsigned divisors[]{1024, 768, 512, 512};
        // hold both the output and fractional phase only at a missing low nibble.
        // A new write wins even on the deadline. A repeated byte cannot rearm the wait.
        unsigned count = 0;
        if (wait_left && !fresh && shift == 0 && phase >= period)
            --wait_left;
        else
            count = ticks(divisors[setting & 3]);
        if (playing) {
            for (unsigned i = 0; i < count; ++i) {
                // A write between nibbles must not replace the high nibble.
                if (shift == 0) {
                    current_byte = latch;
                    // Only slow streams can arrive late at the rounded byte rates.
                    bool wait = wait_mode == Oki6258Wait::direct ||
                                (wait_mode == Oki6258Wait::stream && (setting & 3) < 2);
                    wait_left = wait && fresh ? byte_frames[setting & 3] : 0;
                    fresh = false;
                }
                held = decoder.decode((current_byte >> shift) & 15, setting & 8 ? 2048 : 512);
                shift ^= 4;
            }
        }
        auto value = playing ? float(held) / 2048 : 0.f;
        out[0] = pan & 2 ? 0 : value;
        out[1] = pan & 1 ? 0 : value;
        if (peaks)
            for (unsigned i = 0; i < 2; ++i)
                peaks[0][i] = std::max(peaks[0][i], std::abs(out[i]));
    }
};
#endif
#ifdef VGM_CORE_OKIM6295
struct Oki95 : OkiClock<660> {
    static constexpr unsigned channels = 1;
    static constexpr vgm_chip_support_v1 support{VGM_CHIP_OKIM6295, 0,
                                                 VGM_CAP_REG8 | VGM_CAP_RUNTIME_CLOCK | VGM_CAP_ROM |
                                                     VGM_CAP_BANK | VGM_CAP_TIMING_SAMPLE};
    static constexpr vgm_core_descriptor_v1 descriptor{sizeof(vgm_core_descriptor_v1),
                                                       1,
                                                       "mame.okim6295",
                                                       "MAME OKIM6295",
                                                       "1.2.0",
                                                       "f34f02505e32c1993c6a782b6814232cbfc74e36",
                                                       "BSD-3-Clause",
                                                       &support};
    static bool flags(uint64_t f) { return f <= 1; }
    struct Voice {
        unsigned pos{}, end{}, volume{};
        OkiAdpcm decoder;
        int held{};
    };
    std::array<Voice, 4> voices;
    std::vector<uint8_t> rom;
    unsigned bank{};
    unsigned nmk{};
    std::array<unsigned, 4> pages{};
    int command = -1;
    void reset() {
        reset_clock();
        rom.clear();
        bank = 0;
        nmk = 0;
        pages = {};
        voices = {};
        command = -1;
    }
    // split table entries retain their offset within the first KiB.
    bool split_table(unsigned logical) const { return (nmk & 0x80) && logical < 0x400; }
    unsigned physical(unsigned logical) const {
        if (!nmk)
            return bank + logical;
        unsigned page = split_table(logical) ? logical / 256 : logical / 65536;
        return pages[page] + (logical & 0xffff);
    }
    bool fits(unsigned first, unsigned end, uint64_t size) const {
        // Each mapped interval is contiguous, but adjacent pages can be unrelated.
        while (first < end) {
            unsigned mask = split_table(first) ? 0xff : 0xffff;
            first = std::min(end, (first | mask) + 1);
            if (physical(first - 1) >= size)
                return false;
        }
        return true;
    }
    bool voices_fit(uint64_t size) const {
        for (const auto& v : voices)
            if (!fits(v.pos / 2, v.end / 2, size))
                return false;
        return true;
    }
    bool memory(const vgm_memory_v1& m) {
        if (m.region_kind != VGM_REGION_ROM || m.region_id || m.image_size > 0x4000000 ||
            !voices_fit(m.image_size))
            return false;
        rom.resize(size_t(m.image_size));
        if (m.byte_count)
            std::copy_n(m.bytes, size_t(m.byte_count), rom.data() + m.address);
        return true;
    }
    bool write(const vgm_write_v1& w) {
        if (w.port)
            return false;
        if (w.kind != VGM_WRITE_REG)
            return clock_write(w);
        auto data = w.value;
        switch (w.address) {
        case 12:
            if (data > 1)
                return false;
            setting = data;
            return true;
        case 0x0e:
            nmk = data;
            return voices_fit(rom.size());
        case 0x0f:
            bank = data * 0x40000;
            return voices_fit(rom.size());
        case 0x10:
        case 0x11:
        case 0x12:
        case 0x13:
            pages[w.address - 0x10] = data * 65536;
            return voices_fit(rom.size());
        case 0:
            break;
        default:
            return clock_write(w);
        }
        if (command < 0) {
            if (data & 128)
                command = int(data & 127);
            else
                for (unsigned i = 0; i < 4; ++i)
                    if (data & (8u << i))
                        voices[i] = {};
            return true;
        }
        // Eight-byte aligned entries never cross a 256-byte table boundary.
        unsigned base = physical(unsigned(command) * 8);
        command = -1;
        if (base + 6 > rom.size())
            return false;
        auto address = [&](unsigned p) {
            return ((unsigned(rom[p]) & 3) << 16) | (unsigned(rom[p + 1]) << 8) | rom[p + 2];
        };
        auto first = address(base), last = address(base + 3);
        if (first > last || !fits(first, last + 1, rom.size()))
            return false;
        static constexpr unsigned levels[16]{32, 22, 16, 11, 8, 6, 4, 3, 2};
        const auto volume = levels[data & 15];
        // consume a muted equal-endpoint command without reserving a voice.
        if (first == last)
            return volume == 0;
        for (unsigned i = 0; i < 4; ++i) {
            auto& v = voices[i];
            if ((data & (16u << i)) && v.pos == v.end)
                v = {first * 2, (last + 1) * 2, volume, {}, 0};
        }
        return true;
    }
    static constexpr unsigned peak_voices = 4;
    void sample(float* out, float (*peaks)[1] = nullptr) {
        auto count = ticks(setting ? 132 : 165);
        int sum = 0;
        for (unsigned id = 0; id < peak_voices; ++id) {
            auto& v = voices[id];
            for (unsigned i = 0; i < count; ++i) {
                if (v.pos == v.end) {
                    v.held = 0;
                    break;
                }
                auto packed = rom[physical(v.pos / 2)];
                v.held = v.decoder.decode(v.pos & 1 ? packed & 15 : packed >> 4, 2048) * int(v.volume);
                ++v.pos;
            }
            sum += v.held;
            if (peaks)
                peaks[id][0] = std::max(peaks[id][0], std::abs(float(v.held)) / 65536);
        }
        *out = float(sum) / 65536;
    }
};
#endif
} // namespace
#ifdef VGM_CORE_OKIM6258
extern const vgm_get_plugin_api_fn okim6258_entry = Native<Oki58>::entry;
bool enable_okim6258_wait(Core& core, Oki6258Wait mode) {
    constexpr vgm_host_api_v1 host{sizeof(host), VGM_ABI_MAJOR, VGM_ABI_MINOR, 0};
    if (core.factory.module || core.factory.api != okim6258_entry(host.abi_major, host.abi_minor, &host))
        return false;
    Native<Oki58>::get(core.instance.get())->chip.wait_mode = mode;
    return true;
}
#endif
#ifdef VGM_CORE_OKIM6295
extern const vgm_get_plugin_api_fn okim6295_entry = Native<Oki95>::entry;
#endif
} // namespace vgm
