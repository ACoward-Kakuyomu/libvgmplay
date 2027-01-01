// SPDX-License-Identifier: MIT
#include <vgm/render.hpp>
#include "file_volume.hpp"
#include "../machine/machine.hpp"
#ifdef VGM_ENABLE_PSF1
#include "../machine/psx/machine.hpp"
#endif
#include "../backend/opll_melody.hpp"
#include "original_opll.hpp"
#include "../backend/msm5205.hpp"
#include "../backend/msm5232.hpp"
#include "../backend/okim6258.hpp"
#include "../backend/s98_opna.hpp"
#include "../backend/mdx_opm.hpp"
#include <samplerate.h>
#include <zlib.h>
#include <vgm/scheduler.hpp>
#include <algorithm>
#include <bitset>
#include <cmath>
#include <iterator>
#include <numeric>
#include <sstream>
#include <limits>
#include <string_view>

namespace vgm {
namespace {
#ifdef VGM_CORE_OKIM6258
// only one stable DAC stream may feed the data latch. Check the
// loop entry again with the divider and stream settings inherited from the end.
Oki6258Wait oki_wait_mode(const Song& song, const ChipRequirement& req) {
    if (song.mode != Mode::compatibility || req.clock_hz != 8000000)
        return Oki6258Wait::none;
    unsigned divider = song.metadata.oki_flags & 3;
    unsigned rate = 0;
    std::optional<uint8_t> id;
    bool direct = false, started = false, playing = false;
    auto scan = [&](std::span<const Command> commands) {
        for (const auto& cmd : commands) {
            if (auto* w = std::get_if<Write>(&cmd.payload); w && w->chip == req.chip) {
                auto a = w->reg.address;
                if (a == 0)
                    playing = (w->reg.value & 3) == 2;
                if (a == 1)
                    direct = true;
                if (a >= 8 && a <= 11)
                    return false;
                if (a == 12) {
                    if (playing || w->reg.value > 3)
                        return false;
                    divider = w->reg.value;
                }
            }
            auto* s = std::get_if<Stream>(&cmd.payload);
            if (!s)
                continue;
            if (cmd.opcode == 0x90 && s->chip == req.chip) {
                if (s->port || s->reg != 1 || (id && *id != s->id))
                    return false;
                id = s->id;
                rate = 0;
            } else if (id && s->id == *id) {
                if (cmd.opcode == 0x90)
                    return false;
                if (cmd.opcode == 0x92)
                    rate = s->frequency;
                bool start = cmd.opcode == 0x95 || (cmd.opcode == 0x93 && (s->mode & 15));
                if (start || cmd.opcode == 0x92) {
                    constexpr unsigned rates[]{3906, 5208, 7813, 7813};
                    if (rate != rates[divider])
                        return false;
                    started |= start;
                }
            }
        }
        return true;
    };
    if (!scan(song.commands))
        return Oki6258Wait::none;
    if (!id)
        return direct && divider >= 2 && !(req.required_caps & VGM_CAP_RUNTIME_CLOCK)
                   ? Oki6258Wait::direct : Oki6258Wait::none;
    if (direct || !started || (song.loop && !scan(std::span(song.commands).subspan(*song.loop))))
        return Oki6258Wait::none;
    return Oki6258Wait::stream;
}
#endif

#ifdef VGM_CORE_MSM5205
// identify a single 8 or 16 kHz DATA cadence across all bursts of this instance.
bool pc_engine_data(const Song& song, ChipKey key) {
    if (std::ranges::none_of(song.chips, [](const auto& c) {
            return c.chip.id == ChipId::huc6280 && c.required_caps;
        }))
        return false;
    std::optional<uint64_t> previous;
    int rate = 0, drift = 0;
    bool reset = false, shorter = false, longer = false;
    for (const auto& cmd : song.commands) {
        if (auto* stream = std::get_if<Stream>(&cmd.payload); stream && stream->chip == key)
            return false;
        auto* w = std::get_if<Write>(&cmd.payload);
        if (!w || w->chip != key)
            continue;
        if (w->reg.address == 0) {
            reset = (w->reg.value & 1) != 0;
            if (reset) {
                previous.reset();
                drift = 0;
            }
            continue;
        }
        if (w->reg.address != 1 || reset)
            return false;
        if (previous) {
            const auto gap = cmd.source.tick - *previous;
            if (!rate)
                rate = gap <= 3 ? 16000 : 8000;
            const unsigned low = 44100 / rate;
            if (gap != low && gap != low + 1)
                return false;
            shorter |= gap == low;
            longer |= gap == low + 1;
            // Quantization to integer VGM ticks must not accumulate a whole tick of error.
            drift += int(gap) * rate - 44100;
            if (std::abs(drift) >= rate)
                return false;
        }
        previous = cmd.source.tick;
    }
    return shorter && longer;
}
#endif
// even a later SKCTL reset is explicit. A stream's first byte is
// due immediately, but same-tick file commands can still cancel or retarget it.
bool writes_pokey_skctl(const Song& song, ChipKey key) {
    std::bitset<256> targets, pending;
    auto scan = [&](std::span<const Command> commands) {
        for (const auto& cmd : commands) {
            if (auto* w = std::get_if<Write>(&cmd.payload); w && w->chip == key && w->reg.address == 15)
                return true;
            if (cmd.wait && pending.any())
                return true;
            auto* s = std::get_if<Stream>(&cmd.payload);
            if (!s)
                continue;
            auto id = s->id;
            if (cmd.opcode == 0x90) {
                targets[id] = s->chip == key && s->reg == 15;
                pending[id] = false;
            } else if (cmd.opcode == 0x94) {
                if (id == 255)
                    pending.reset();
                else
                    pending[id] = false;
            } else if (cmd.opcode == 0x95 || (cmd.opcode == 0x93 && (s->mode & 15))) {
                pending[id] = targets[id];
            }
        }
        return false;
    };
    if (scan(song.commands))
        return true;
    // A setup or start at the tail can carry into the loop's first wait.
    return song.loop && targets.any() && scan(std::span(song.commands).subspan(*song.loop));
}

struct Track {
    Core core;
    double gain, paired_gain;
    TrackMix settings;
    double current, target;
    uint64_t num, den;
    // PCM indices are absolute. Keep the interpolation pair across refill boundaries.
    uint64_t phase{}, index{}, base{}, received{}, expected{}, tick{}, remainder{};
    std::vector<float> pcm;
    bool bad{};
    std::unique_ptr<SRC_STATE, decltype(&src_delete)> converter{nullptr, src_delete};
    std::vector<float> filtered;
    size_t cursor{};
    unsigned images{}, warned{}, ramp{};
    SynchronousVoices* monitor{};
    const vgm_voice_api_v1* voice_api{};
    const vgm_pcm_voice_api_v1* pcm_api{};
    const vgm_peak_api_v1* peak_api{};
    std::vector<vgm_peak_info_v1> peak_list;
    bool measuring{};
    uint64_t peak_begin{};
    vgm_status peak_status{VGM_OK};
    std::vector<VoiceInfo> voices;
    Status apply_voices(ChipKey key) {
        bool solo = std::ranges::any_of(voices, &VoiceInfo::solo);
        for (auto& v : voices) {
            if (!(v.capabilities & VGM_VOICE_INFO_MUTE))
                continue;
            const bool muted = v.mute || (solo && !v.solo);
            if (monitor)
                monitor->mute(v.id,muted);
            else if (voice_api->set_mute(core.instance.get(), v.id, muted) != VGM_OK)
                return Diagnostic{ErrorCode::core_failure, "voice mute failed", {}, key};
        }
        return {};
    }
    vgm_status reset_peaks() {
        peak_begin = expected;
        if (monitor) {
            monitor->clear(measuring);
            return peak_status = VGM_OK;
        }
        return peak_status = peak_api->clear(core.instance.get());
    }
    bool recording{}, new2{}, upd_slave{}, asic219{}, initialize_pokey{};
    const char* advance_error(const char* reason) const {
        if (std::string_view(core.factory.descriptor.core_id) == "tetorica.nes")
            return "NES advance failed (check DMC RAM supply)";
        if (std::string_view(core.factory.descriptor.core_id) == "mame.ics2115")
            return "ICS2115 advance failed (check sample ROM supply)";
        if (std::string_view(core.factory.descriptor.core_id) == "pinmame.bsmt2000")
            return "BSMT2000 advance failed (check sample ROM supply)";
        return upd_slave ? "uPD7759 slave advance failed (check FIFO data at DRQ deadline)" : reason;
    }
    std::vector<uint8_t> melody, opll_rhythm;
    bool custom_melody{}, default_rhythm{};
    bool s98_opna{};
    bool fmp_opna{};
    std::span<const uint8_t> opna_ram;
    bool mdx_opm{};
    uint8_t ay_pan{};
    std::array<uint8_t, VGM_MAX_CHANNELS> mute{};
    Status restore(ChipKey key, const std::vector<uint8_t>& rhythm, const std::vector<uint8_t>& opl4_rom) {
        images = 0;
        recording = new2 = false;
        if (ay_pan) {
            vgm_write_v1 mask{sizeof(mask), VGM_WRITE_STEREO, 0, 0, 63u ^ ay_pan, 8, 0, 0};
            if (core.factory.api->write(core.instance.get(), &mask) != VGM_OK)
                return Diagnostic{ErrorCode::core_failure, "S98 PSG PAN initialization failed", {}, key};
        }
        if (s98_opna) {
            // Preserve reset IRQ bits and enable FM4-6 before the first logged write.
            vgm_write_v1 mode{sizeof(mode), VGM_WRITE_PORT, 0, 0x29, 0x9f, 8, 0, 0};
            if (core.factory.api->write(core.instance.get(), &mode) != VGM_OK)
                return Diagnostic{ErrorCode::core_failure, "S98 OPNA initialization failed", {}, key};
        }
#ifdef VGM_CORE_YAMAHA
        if (s98_opna || fmp_opna)
            enable_s98_opna_retrigger(core);
        if (mdx_opm)
            enable_mdx_opm_retrigger(core);
#endif
        if (initialize_pokey) {
            vgm_write_v1 skctl{sizeof(skctl), VGM_WRITE_REG, 0, 15, 3, 8, 0, 0};
            if (core.factory.api->write(core.instance.get(), &skctl) != VGM_OK)
                return Diagnostic{ErrorCode::core_failure, "POKEY SKCTL initialization failed", {}, key};
        }
        auto load_bank = [&](uint32_t id, const std::vector<uint8_t>& data) -> Status {
            const bool drums = id == VGM_EXT_OPLL_RHYTHM;
            const void* table{};
            const auto rc = core.query_extension(id, 1, 0, &table);
            if (rc == VGM_UNSUPPORTED && drums && default_rhythm)
                return {};
            if (rc == VGM_UNSUPPORTED)
                return Diagnostic{ErrorCode::unsupported, drums ? "no OPLL rhythm extension" : "no custom OPLL melody extension", {}, key};
            auto* api = static_cast<const vgm_opll_melody_api_v1*>(table);
            if (rc != VGM_OK || !api || api->struct_size < sizeof(*api) || api->major != 1 || api->reserved || !api->load) {
                // Only a usable extension opts into implicit rhythm transfer.
                if (drums && default_rhythm && rc == VGM_OK)
                    return {};
                return Diagnostic{ErrorCode::core_failure, "invalid OPLL bank extension", {}, key};
            }
            if (api->load(core.instance.get(), data.data(), uint32_t(data.size())) != VGM_OK)
                return Diagnostic{ErrorCode::core_failure, drums ? "OPLL rhythm rejected" : "custom melody rejected (check chip type)", {}, key};
            return {};
        };
        if (!opll_rhythm.empty()) {
            if (auto err = load_bank(VGM_EXT_OPLL_RHYTHM, opll_rhythm))
                return err;
        }
        if (custom_melody) {
            if (auto err = load_bank(VGM_EXT_OPLL_MELODY, melody))
                return err;
        } else if (!melody.empty()) {
            vgm_memory_v1 m{sizeof(m), VGM_REGION_ROM, 0, 0, 120, 0, 120, melody.data()};
            if (core.factory.api->write_memory(core.instance.get(), &m) != VGM_OK)
                return Diagnostic{ErrorCode::core_failure, "OPLL melody rejected (check CRC32)", {}, key};
        }
        if (key.id == ChipId::ymf278b && !opl4_rom.empty()) {
            vgm_memory_v1 m{sizeof(m), VGM_REGION_ROM, 0, 0, 0x200000, 0, 0x200000, opl4_rom.data()};
            if (!core.factory.api->write_memory ||
                core.factory.api->write_memory(core.instance.get(), &m) != VGM_OK)
                return Diagnostic{ErrorCode::unsupported, "OPL4 ROM rejected", {}, key};
            images = 1;
            return {};
        }
        if (!opna_ram.empty()) {
            vgm_memory_v1 ram{sizeof(ram), VGM_REGION_RAM, 0, 0, 0x40000, 0, opna_ram.size(), opna_ram.data()};
            if (!core.factory.api->write_memory ||
                core.factory.api->write_memory(core.instance.get(), &ram) != VGM_OK)
                return Diagnostic{ErrorCode::unsupported, "OPNA ADPCM RAM rejected", {}, key};
            images |= 1;
        }
        if (key.id != ChipId::ym2608 || rhythm.empty())
            return {};
        vgm_memory_v1 m{sizeof(m), VGM_REGION_ROM, 1, 0, 8192, 0, 8192, rhythm.data()};
        if (!core.factory.api->write_memory ||
            core.factory.api->write_memory(core.instance.get(), &m) != VGM_OK)
            return Diagnostic{ErrorCode::unsupported, "OPNA rhythm ROM rejected", {}, key};
        images |= 2;
        return {};
    }
    // Return the missing region bit before a key-on or wave header fetch.
    unsigned missing(ChipId id, const RegisterWrite& w) {
        auto a = w.address, v = w.value;
        bool start = (v & 0x80) && !(v & 1);
        bool keys = !(v & 0x80) && (v & 63);
        if ((id == ChipId::ym2608 && w.port == 1) || id == ChipId::y8950) {
            const unsigned control = id == ChipId::ym2608 ? 0 : 7;
            if (a == control)
                recording = (v & 0xe1) == 0x60;
            else if (a == control + 8 && recording)
                images |= 1;
        }
        switch (id) {
        case ChipId::k053260:
            if (a == 0x28 && (v & 15))
                return 1u & ~images;
            break;
        case ChipId::x1_010:
            if (a < 128 && !(a & 7) && (v & 3) == 1)
                return 1u & ~images;
            break;
        case ChipId::ga20:
            if ((a & 7) == 6 && (v & 2))
                return 1u & ~images;
            break;
        case ChipId::c140:
            if (a < (asic219 ? 0x100u : 0x180u) && (a & 15) == 5 && (v & 128) && !(asic219 && (v & 4)))
                return 1u & ~images;
            break;
        case ChipId::k054539:
            if (a == 0x214 && v)
                return 1u & ~images;
            break;
        case ChipId::upd7759:
            if (!upd_slave && a == 1 && !v)
                return 1u & ~images;
            break;
        case ChipId::ymz280b:
            if ((a & 0xe3) == 1 && (v & 128) && (v & 96))
                return 1u & ~images;
            break;
        case ChipId::okim6295:
            if (!a && (v & 128))
                return 1u & ~images;
            break;
        case ChipId::sega_pcm:
            if (w.kind == WriteKind::mmio && (a & 0x87) == 0x86 && !(v & 1))
                return 1u & ~images;
            break;
        case ChipId::ym2608:
            if (!w.port && a == 0x10 && keys)
                return 2u & ~images;
            if (w.port == 1 && a == 0 && start && (v & 0x20) && !(v & 0x40))
                return 1u & ~images;
            break;
        case ChipId::ym2610:
            if (w.port == 1 && a == 0 && keys)
                return 1u & ~images;
            if (!w.port && a == 0x10 && start)
                return 2u & ~images;
            break;
        case ChipId::y8950:
            if (a == 7 && start && (v & 0x20) && !(v & 0x40))
                return 1u & ~images;
            break;
        case ChipId::ymf278b:
            if (w.port == 1 && a == 5)
                new2 = (v & 2) != 0;
            if (new2 && w.port == 2 && !images &&
                ((a >= 8 && a < 32) || (a >= 0x68 && a < 0x80 && (v & 128))))
                return 1;
            break;
        default:
            break;
        }
        return 0;
    }
    bool convert(uint32_t rate, bool last, uint64_t program_frames) {
        if (!converter)
            return true;
        auto channels = core.format.channels;
        filtered.erase(filtered.begin(), filtered.begin() + cursor);
        cursor = 0;
        if (last) {
            // Keep the existing log tail. A program can require more silence
            // because its output length rounds up, even when downsampling.
            uint64_t padding = 1;
            if (program_frames) {
                // ceil(frames * num / (den * rate)), without a wide product.
                uint32_t rem = 0;
                auto whole = advance_ratio(program_frames / den, uint32_t(num), rate, rem);
                const auto tail = (program_frames % den) * num + rem * den;
                const auto divisor = den * rate;
                const auto extra = tail / divisor + (tail % divisor != 0);
                if (!whole || *whole > UINT64_MAX - extra)
                    return false;
                const auto required = *whole + extra;
                if (required > received)
                    padding = required - received;
            }
            if (padding > (pcm.max_size() - pcm.size()) / channels)
                return false;
            pcm.resize(pcm.size() + size_t(padding) * channels);
        }
        size_t input = pcm.size();
        constexpr long chunk = 2048;
        pcm.resize(input + channels * chunk);
        SRC_DATA d{};
        d.data_in = pcm.data();
        d.input_frames = long(input / channels);
        d.data_out = pcm.data() + input;
        d.output_frames = chunk;
        d.src_ratio = double(rate) * den / num;
        d.end_of_input = last;
        do {
            if (src_process(converter.get(), &d) != 0)
                return false;
            if (!d.input_frames_used && !d.output_frames_gen) {
                if (d.input_frames)
                    return false;
                break;
            }
            filtered.insert(filtered.end(), d.data_out, d.data_out + d.output_frames_gen * channels);
            d.data_in += d.input_frames_used * channels;
            d.input_frames -= d.input_frames_used;
        } while (d.input_frames || d.output_frames_gen == chunk);
        base = received;
        pcm.clear();
        return true;
    }
    static vgm_status VGM_CALL emit(void* user, uint64_t first, const float* data, uint32_t count) noexcept {
        auto& s = *static_cast<Track*>(user);
        if (s.bad || !data || !count || first != s.received || count > s.expected - first) {
            s.bad = true;
            return VGM_SINK_ERROR;
        }
        size_t n = size_t(count) * s.core.format.channels;
        for (size_t i = 0; i < n; i++)
            if (!std::isfinite(data[i])) {
                s.bad = true;
                return VGM_SINK_ERROR;
            }
        // Capacity is reserved before entering the plugin.
        s.pcm.insert(s.pcm.end(), data, data + n);
        s.received += count;
        return VGM_OK;
    }
    Status setup_converter(Quality quality, uint32_t rate, ChipKey key) {
        if (quality == Quality::band_limited && num != den * rate) {
            int error = 0;
            converter.reset(src_new(SRC_SINC_MEDIUM_QUALITY, core.format.channels, &error));
            if (!converter)
                return Diagnostic{ErrorCode::core_failure, src_strerror(error), {}, key};
        }
        return {};
    }
    bool advance(Time t, Machine* device = nullptr, unsigned tenths = 0) {
        // Each scheduler window spans <=256 ticks, with reduced 32-bit rate terms.
        uint64_t value = (t.tick - tick) * num + remainder;
        if (UINT64_MAX - expected < value / (44100 * den))
            return false;
        expected += value / (44100 * den);
        remainder = value % (44100 * den);
        tick = t.tick;
        // Fractional tick is absolute. Only the integer-tick remainder carries forward.
        auto extra = (remainder + ((uint64_t(t.frac) * num) >> 32)) / (44100 * den);
        if (device && tenths)
            extra = (10 * remainder + tenths * num) / (441000 * den);
        if (UINT64_MAX - expected < extra)
            return false;
        expected += extra;
        if (device) {
            const auto old = pcm.size();
            pcm.resize(size_t(expected - base) * core.format.channels);
            auto block = std::span(pcm).subspan(old);
            if (device->drain(block) != block.size() ||
                !std::ranges::all_of(block, [](float sample) { return std::isfinite(sample); }))
                return false;
            received = expected;
            return true;
        }
        pcm.reserve(size_t(expected - base) * core.format.channels);
        vgm_time_v1 time{t.tick, t.frac, 0};
        bool ok = core.factory.api->advance_to(core.instance.get(), &time, emit, this) == VGM_OK && !bad &&
                  received == expected;
        // Only intermediate sub-tick writes need the integer baseline for the next advance.
        // At a fractional program endpoint keep the actual count for peak queries and resets.
        if (!tenths)
            expected -= extra;
        return ok;
    }
    void mix(double* sum, uint32_t rate) {
        if (ramp) {
            current += (target - current) / ramp;
            if (!--ramp)
                current = target;
        }
        auto count = core.format.channels;
        auto left = converter ? 0 : std::min(index, received - 1);
        auto right = converter ? 0 : std::min(left + 1, received - 1);
        auto modulus = rate * den;
        double fraction = double(phase) / double(modulus);
        for (unsigned ch = 0; ch < count; ch++) {
            auto role = core.format.channel_roles[ch];
            double value;
            if (converter)
                value = filtered[cursor + ch];
            else {
                double a = pcm[(left - base) * count + ch], b = pcm[(right - base) * count + ch];
                value = std::lerp(a, b, fraction);
            }
            auto sample = value * (role == VGM_OUTPUT_SSG ? paired_gain : gain);
            if (role != VGM_OUTPUT_RIGHT && !(mute[ch] & 1))
                sum[0] += sample;
            if (role != VGM_OUTPUT_LEFT && !(mute[ch] & 2))
                sum[1] += sample;
        }
        if (converter) {
            cursor += count;
            return;
        }
        phase += num;
        index += phase / modulus;
        phase %= modulus;
    }
};
} // namespace
// Project the exact loop boundary onto the playback clock only after repetition.
static std::optional<uint64_t> end_after(const Song& song, uint64_t repeats) {
    uint64_t end = song.ticks, whole = song.loop_ticks;
    if (song.s98) {
        const auto& s = *song.s98;
        whole = s.loop_whole;
        auto fraction = s.end_fraction;
        auto extra = advance_ratio(repeats, s.loop_fraction, s.denominator, fraction);
        if (!extra || *extra > UINT64_MAX - end)
            return {};
        end += *extra;
    }
    if (whole && repeats > (UINT64_MAX - end) / whole)
        return {};
    return end + repeats * whole;
}

struct Renderer::State {
#ifdef VGM_ENABLE_PSF1
    struct SeekPoint {
        uint64_t position, elapsed, phase, index, base, received, expected, tick, remainder;
        size_t cursor, first_warning, last_warning;
        std::unique_ptr<psx::Console::Snapshot> console;
        std::vector<float> pcm, filtered;
        decltype(Track::converter) converter;

        static decltype(converter) clone(SRC_STATE* src) {
            auto* copy = src ? src_clone(src, nullptr) : nullptr;
            if (src && !copy)
                throw std::bad_alloc{};
            return {copy, src_delete};
        }
        bool fits() const {
            const auto& bus = console->bus;
            return sizeof(*this) + sizeof(*console) + bus.ram.capacity() +
                   sizeof(uint16_t) * bus.sound.capacity() + (converter ? 320 * 1024 : 0) +
                   sizeof(float) * (pcm.capacity() + filtered.capacity()) <= PsfImage::point_bytes;
        }
    };
    psx::Console* console{};
    // Insertion order is independent of playback order after a backward seek.
    std::vector<std::unique_ptr<SeekPoint>> points;
    size_t slots{};
    size_t warning_start{};
    uint64_t capture_at{};
    void schedule_capture() {
        const auto next = position + 4ull * rate;
        capture_at = console && !observer && next <= Machine::max_seek_seconds * rate &&
                     next < frames ? next : 0;
    }
    void capture() {
        schedule_capture();
        if (elapsed == ticks || std::ranges::any_of(points, [&](const auto& p) {
                return p->position == position;
            }))
            return;
        try {
            if (points.size() == slots)
                points.erase(points.begin());
            auto saved = console->save_for_seek();
            if (!saved)
                return;
            const auto& t = tracks.begin()->second;
            auto p = std::make_unique<SeekPoint>(position, elapsed, t.phase, t.index, t.base,
                t.received, t.expected, t.tick, t.remainder, t.cursor, warning_start, warnings.size(),
                std::move(saved), t.pcm, t.filtered, SeekPoint::clone(t.converter.get()));
            if (p->fits())
                points.push_back(std::move(p));
        } catch (const std::bad_alloc&) {
            invalidate();
            console = nullptr; // Disable the optional optimization for this session.
        }
    }
    bool restore_point(uint64_t frame) {
        const SeekPoint* point = nullptr;
        for (const auto& candidate : points)
            if (candidate->position <= frame && (!point || candidate->position > point->position))
                point = candidate.get();
        if (!point)
            return false;
        const auto& p = *point;
        try {
            auto saved = std::make_unique<psx::Console::Snapshot>(*p.console);
            auto pcm = p.pcm, filtered = p.filtered;
            auto converter = SeekPoint::clone(p.converter.get());
            // Replay just the run-time warnings from the skipped prefix, in order.
            size_t budget = 512 * 1024;
            for (size_t i = p.first_warning; i < p.last_warning; ++i) {
                const auto bytes = sizeof(Diagnostic) + warnings[i].message.size() + 1;
                if (bytes > budget)
                    return false;
                budget -= bytes;
            }
            std::vector<Diagnostic> prefix(warnings.begin() + p.first_warning,
                                           warnings.begin() + p.last_warning);
            warnings.insert(warnings.end(), std::make_move_iterator(prefix.begin()),
                            std::make_move_iterator(prefix.end()));
            // No allocation or fallible operation after committing the warnings.
            console->restore_for_seek(std::move(*saved));
            position = p.position;
            elapsed = p.elapsed;
            schedule_capture();
            auto& t = tracks.begin()->second;
            t.phase = p.phase;
            t.index = p.index;
            t.base = p.base;
            t.received = p.received;
            t.expected = p.expected;
            t.tick = p.tick;
            t.remainder = p.remainder;
            t.cursor = p.cursor;
            t.pcm.swap(pcm);
            t.filtered.swap(filtered);
            t.converter.swap(converter);
            t.bad = false;
            t.current = t.target;
            t.ramp = 0;
            t.peak_status = VGM_OK;
            t.peak_begin = 0;
            return true;
        } catch (const std::bad_alloc&) {
            invalidate();
            console = nullptr;
            return false;
        }
    }
#endif
    void invalidate() {
#ifdef VGM_ENABLE_PSF1
        decltype(points){}.swap(points);
        capture_at = 0;
#endif
    }
    const Song& source;
    std::vector<uint8_t> rhythm, opl4_rom;
    std::optional<uint64_t> repeats;
    std::optional<Scheduler> scheduler;
    std::unique_ptr<Machine> machine;
    std::optional<ChipKey> synchronous;
    unsigned tenths{};
    uint64_t fade_end;
    std::map<ChipKey, Track> tracks;
    std::vector<TrackInfo> info;
    std::vector<Diagnostic> warnings;
    uint32_t rate;
    uint64_t ticks, frames, fade, position{}, elapsed{};
    bool natural_end{}, t6w28{};
    double master_gain, peak{};
    State(const Song& song, const RenderOptions& o, uint64_t duration, uint64_t length,
          std::optional<uint64_t> loops)
        : source(song), rhythm(o.opna_rhythm), opl4_rom(o.opl4_rom), repeats(loops), scheduler(std::in_place, song, loops),
          rate(o.rate), ticks(duration), frames(length),
          fade(uint64_t(std::min(double(length), std::round(o.fade_seconds * rate)))),
          master_gain(o.master_gain) { fade_end = length; }
    OperationObserver observer{};
    void* user{};
    bool replay{}, peak_ready{true};
    uint64_t generation{};
    Status rewind_to(uint64_t frame) {
#ifdef VGM_ENABLE_PSF1
        warning_start = warnings.size();
        if (!frame)
            invalidate();
        if (restore_point(frame))
            return {};
#else
        (void)frame;
#endif
        if (machine) {
            if (auto error = machine->restart())
                return error;
        } else
            scheduler.emplace(source, repeats);
        elapsed = position = 0;
        for (auto& [key, t] : tracks) {
            if ((synchronous != key && t.core.factory.api->reset(t.core.instance.get()) != VGM_OK) ||
                (t.converter && src_reset(t.converter.get()) != 0))
                return Diagnostic{ErrorCode::core_failure, "seek reset failed", {}, key};
            if (t.voice_api || t.monitor)
                if (auto err = t.apply_voices(key))
                    return err;
            if (synchronous != key)
                if (auto err = t.restore(key, rhythm, opl4_rom))
                    return err;
            t.peak_status = VGM_OK;
            t.peak_begin = 0;
            t.phase = t.index = t.base = t.received = t.expected = t.tick = t.remainder = t.cursor = 0;
            t.current = t.target;
            t.ramp = 0;
            t.bad = false;
            t.filtered.clear();
            t.pcm.clear();
        }
#ifdef VGM_ENABLE_PSF1
        schedule_capture();
#endif
        return {};
    }
    void update_mix() {
        bool solo = std::ranges::any_of(tracks, [](const auto& pair) { return pair.second.settings.solo; });
        for (auto& [key, t] : tracks) {
            auto& mix = t.settings;
            double target = (mix.mute || (solo && !mix.solo)) ? 0 : mix.gain;
            if (target != t.target) {
                t.target = target;
                t.ramp = rate / 200; // 5 ms
            }
        }
    }
    std::pair<uint64_t, uint64_t> file_position(uint64_t tick) const {
        if (tick < source.ticks || !source.loop_ticks)
            return {tick, 0};
        if (natural_end && tick == ticks)
            return {source.ticks, *repeats};
        uint64_t i = (tick - source.ticks) / source.loop_ticks;
        if (source.s98 && source.s98->loop_fraction) {
            uint64_t hi = (tick - source.ticks) / source.s98->loop_whole;
            i = 0;
            while (i < hi) {
                const auto mid = i + (hi - i + 1) / 2;
                auto boundary = end_after(source, mid);
                if (boundary && *boundary <= tick)
                    i = mid;
                else
                    hi = mid - 1;
            }
        }
        const auto elapsed_in_loop = tick - *end_after(source, i);
        return {source.ticks - source.loop_ticks + std::min(source.loop_ticks, elapsed_in_loop), i + 1};
    }
    Status fill() {
        uint64_t end = elapsed + std::min<uint64_t>(ticks - elapsed, 256);
        for (auto& [key, s] : tracks) {
            if (s.converter)
                continue;
            auto drop = std::min(s.index, s.received ? s.received - 1 : 0) - s.base;
            s.pcm.erase(s.pcm.begin(), s.pcm.begin() + drop * s.core.format.channels);
            s.base += drop;
        }
        for (;;) {
            auto result = machine ? machine->next(end == ticks && tenths ? end - 1 : end,
                                                  end == ticks ? tenths : 0, replay)
                                  : scheduler->next({end});
            if (machine) {
                if (auto warning = machine->take_warning())
                    warnings.push_back(std::move(*warning));
            }
            if (auto* d = std::get_if<Diagnostic>(&result))
                return *d;
            auto& step = std::get<Step>(result);
            if (machine && !step.write)
                break;
            if (machine && !tracks.contains(step.write->chip))
                return machine->missing_target(step.write->chip, step.time.tick);
            if (machine && synchronous == step.write->chip)
                return Diagnostic{ErrorCode::unsupported, "invalid machine write target", {}, step.write->chip};
            ChipKey target = step.write ? step.write->chip : ChipKey{};
            const bool paired = t6w28 && target.id == ChipId::sn76489;
            if (paired)
                target.instance = 0;
            if (step.write && tracks.contains(target)) {
                auto& op = *step.write;
                auto& track = tracks.at(target);
                if (!track.advance(step.time))
                    return Diagnostic{ErrorCode::core_failure, track.advance_error("advance failed"), op.source, op.chip};
                auto& core = track.core;
                bool applied = true;
                vgm_status rc;
                if (auto* w = std::get_if<RegisterWrite>(&op.payload)) {
                    vgm_write_v1 reg{sizeof(reg), uint32_t(w->kind), w->port, w->address,
                                     w->value,    w->width_bits,     0,       0};
                    if (paired && w->kind == WriteKind::reg) {
                        reg.kind = VGM_WRITE_PORT;
                        reg.port = 1 - op.chip.instance;
                    }
                    if (auto missing = track.missing(op.chip.id, *w)) {
                        Diagnostic error{ErrorCode::unsupported,
                                         op.chip.id == ChipId::ym2608 && missing == 2
                                             ? "missing OPNA rhythm ROM"
                                             : "missing sample image for region " +
                                                   std::to_string(missing - 1),
                                         op.source, op.chip};
                        if (source.mode == Mode::strict)
                            return error;
                        if (!(track.warned & missing)) {
                            warnings.push_back(error);
                            track.warned |= missing;
                        }
                        // Suppress only the operation requiring the missing data.
                        applied = false;
                        rc = VGM_OK;
                    } else {
                        rc = core.factory.api->write(core.instance.get(), &reg);
                        if (rc == VGM_UNSUPPORTED && track.default_rhythm && w->address == 14 && (w->value & 32))
                            return Diagnostic{ErrorCode::unsupported, "YM2413 rhythm unsupported by selected core",
                                              op.source, op.chip};
                        if (rc == VGM_UNSUPPORTED &&
                            (op.chip.id == ChipId::ymz280b || op.chip.id == ChipId::okim6258 ||
                             op.chip.id == ChipId::okim6295 || op.chip.id == ChipId::saa1099 ||
                             op.chip.id == ChipId::msm5232 || op.chip.id == ChipId::bsmt2000 ||
                             op.chip.id == ChipId::ics2115 ||
                             (op.chip.id == ChipId::rf5c68 && w->kind == WriteKind::reg))) {
                            const char* name = op.chip.id == ChipId::ymz280b ? "YMZ280B"
                                             : op.chip.id == ChipId::okim6258 ? "OKIM6258"
                                             : op.chip.id == ChipId::okim6295 ? "OKIM6295"
                                             : op.chip.id == ChipId::ics2115  ? "ICS2115"
                                             : op.chip.id == ChipId::bsmt2000 ? "BSMT2000"
                                             : op.chip.id == ChipId::msm5232  ? "MSM5232"
                                             : op.chip.id == ChipId::saa1099  ? "SAA1099"
                                                                              : "RF5C68";
                            std::ostringstream detail;
                            detail << "unsupported " << name
                                   << " write: register 0x" << std::hex << w->address << ", value 0x" << w->value;
                            if (op.chip.id == ChipId::bsmt2000 && w->address >= 0x6d &&
                                w->address != 0x77 && w->address < 0x7f)
                                detail << " (compressed voice unsupported)";
                            return Diagnostic{ErrorCode::core_failure, detail.str(), op.source, op.chip};
                        }
                    }
                } else {
                    auto& m = std::get<MemoryWrite>(op.payload);
                    vgm_memory_v1 mem{sizeof(mem),    uint32_t(m.region),
                                      m.region_id,    0,
                                      m.image_size,   m.address,
                                      m.bytes.size(), reinterpret_cast<const uint8_t*>(m.bytes.data())};
                    rc = core.factory.api->write_memory(core.instance.get(), &mem);
                    if (rc != VGM_OK && op.chip.id == ChipId::k053260) {
                        std::ostringstream detail;
                        detail << "K053260 ROM write failed: size 0x" << std::hex << m.image_size
                               << ", address 0x" << m.address << ", length 0x" << m.bytes.size();
                        return Diagnostic{ErrorCode::core_failure, detail.str(), op.source, op.chip};
                    }
                    if (rc == VGM_OK && !m.bytes.empty() && m.region_id < 2)
                        track.images |= 1u << m.region_id;
                }
                if (rc != VGM_OK) {
                    auto reason = rc == VGM_CORE_ERROR && op.chip.id == ChipId::nes_apu
                                      ? "NES write failed (check DMC RAM supply)"
                                      : "core write failed";
                    return Diagnostic{ErrorCode::core_failure, reason, op.source, op.chip};
                }
                if (observer && applied)
                    observer(user, {&op, machine ? step.time.tick : scheduler->file_tick(), step.stream, replay});
            }
            // A natural end may still have multiple writes before the End opcode.
            if (!machine && (step.eos || (step.time.tick == end && (!natural_end || end < ticks))))
                break;
        }
        for (auto& [key, s] : tracks) {
            const unsigned part = end == ticks ? tenths : 0;
            // Round the final plugin deadline upward to Q32 so an exactly
            // completed native interval is not dropped (e.g. 1 ms at 32 kHz).
            Time to{end - (part != 0), uint32_t(((uint64_t(part) << 32) + 9) / 10)};
            auto* device = synchronous == key ? machine.get() : nullptr;
            if (!s.advance(to, device, part))
                return Diagnostic{ErrorCode::core_failure, device ? "invalid synchronous PCM" :
                                      s.advance_error("invalid or missing native PCM"), {}, key};
            // A complete song can be shorter than one native interval. The SRC already
            // zero-extends the final partial interval. Give the linear path the same endpoint.
            if (end == ticks && frames && !s.received && !s.converter) {
                s.pcm.resize(s.core.format.channels);
                s.received = 1;
            }
            if (!s.convert(rate, end == ticks, machine ? frames : 0))
                return Diagnostic{ErrorCode::core_failure, "sample rate conversion failed", {}, key};
        }
        elapsed = end;
        return {};
    }
};
Renderer::Renderer() = default;
Renderer::~Renderer() = default;
Renderer::Renderer(Renderer&&) noexcept = default;
uint32_t Renderer::rate() const {
    return state->rate;
}
uint64_t Renderer::position() const {
    return state->position;
}
std::span<const TrackInfo> Renderer::tracks() const { return state->info; }
PlaybackPosition Renderer::playback_position() const {
    const auto& s = *state;
    const auto t = play_tick();
    const bool ended = position() == frames();
    const auto [file, loops] = s.file_position(t);
    return {position(), t, file, loops, frames() == UINT64_MAX ? std::nullopt : std::optional{frames()},
            !ended && s.fade_end - position() <= s.fade, ended};
}
uint64_t Renderer::frames() const {
    return state->frames;
}
uint64_t Renderer::play_tick() const {
    if (position() == frames())
        return state->ticks - (state->tenths != 0);
    return position() / rate() * 44100 + position() % rate() * 44100 / rate();
}
uint64_t Renderer::file_tick() const {
    return state->file_position(play_tick()).first;
}
Status Renderer::seek_seconds(double seconds) {
    double frame = seconds * rate();
    if (!std::isfinite(frame) || frame < 0 || frame >= 0x1p63)
        return Diagnostic{ErrorCode::invalid_input, "invalid seek time", {}, {}};
    return seek(uint64_t(frame));
}
Status Renderer::seek(uint64_t frame) {
    auto& s = *state;
    if (frame > s.frames || frame > INT64_MAX)
        return Diagnostic{ErrorCode::invalid_input, "seek past end", {}, {}};
    if (s.machine && frame > Machine::max_seek_seconds * s.rate)
        return Diagnostic{ErrorCode::overflow, "program seek time limit", {}, {}};
    ++s.generation;
    if (s.observer)
        s.observer(s.user, {nullptr, 0, false, true});
    s.peak_ready = false;
    if (auto error = s.rewind_to(frame)) {
        s.invalidate();
        return error;
    }
    s.peak = 0;
    struct ReplayScope {
        bool& active;
        ~ReplayScope() { active = false; }
    } replay{s.replay};
    s.replay = true;
    float scratch[1024];
    while (s.position < frame) {
        auto result = pull({scratch, 2 * size_t(std::min<uint64_t>(512, frame - s.position))});
        if (auto* err = std::get_if<Diagnostic>(&result))
            return *err;
    }
    for (auto& [key, t] : s.tracks) {
        if (t.measuring)
            t.reset_peaks();
    }
    s.peak_ready = true;
    s.peak = 0;
    return {};
}
double Renderer::peak() const {
    return state->peak;
}
std::span<const Diagnostic> Renderer::warnings() const {
    return state->warnings;
}
bool Renderer::synchronous() const { return state->synchronous.has_value(); }

Result<Renderer> Renderer::open_program(const Song& layout, const Registry& registry, const RenderOptions& o,
                                        ProgramRender program) {
    if (!program.machine || layout.chips.empty() || layout.loop || !layout.commands.empty() ||
        o.fade_seconds != 0 || (program.synchronous &&
        std::ranges::count(layout.chips, program.synchronous->chip, &ChipRequirement::chip) != 1))
        return Diagnostic{ErrorCode::invalid_input, "invalid machine routing or options", {}, {}};
    if (std::holds_alternative<std::optional<uint64_t>>(o.loops))
        return Diagnostic{ErrorCode::unsupported, "program repeats unavailable", {}, {}};
    return open_impl(layout, registry, o, &program);
}

Result<Renderer> Renderer::open(const Song& song, const Registry& registry, const RenderOptions& o) {
    return open_impl(song, registry, o, nullptr);
}

Result<Renderer> Renderer::open_impl(const Song& song, const Registry& registry, const RenderOptions& o,
                                     ProgramRender* program) {
    if (!std::isfinite(o.master_gain) || o.master_gain < 0)
        return Diagnostic{ErrorCode::invalid_input, "invalid master gain", {}, {}};
    if (!o.opl4_rom.empty() || o.opl4_crc32) {
        if (o.opl4_rom.size() != 0x200000 ||
            std::ranges::none_of(song.chips, [](const auto& req) { return req.chip.id == ChipId::ymf278b; }))
            return Diagnostic{ErrorCode::invalid_input, "OPL4 ROM requires YMF278B and exactly 2097152 bytes", {}, {}};
        for (const auto& cmd : song.commands)
            if (auto* block = std::get_if<Block>(&cmd.payload); block && block->type == 0x84)
                return Diagnostic{ErrorCode::invalid_input, "OPL4 ROM conflicts with embedded 0x84", cmd.source, {}};
        if (o.opl4_crc32 && *o.opl4_crc32 != crc32(0, o.opl4_rom.data(), 0x200000))
            return Diagnostic{ErrorCode::invalid_input, "OPL4 ROM CRC32 mismatch", {}, {}};
    }
    if (!o.opna_rhythm.empty() || o.opna_crc32) {
        if (o.opna_rhythm.size() != 8192 ||
            std::ranges::none_of(song.chips, [](const auto& req) { return req.chip.id == ChipId::ym2608; }))
            return Diagnostic{
                ErrorCode::invalid_input, "OPNA rhythm requires YM2608 and exactly 8192 bytes", {}, {}};
        if (o.opna_crc32 && *o.opna_crc32 != crc32(0, o.opna_rhythm.data(), 8192))
            return Diagnostic{ErrorCode::invalid_input, "OPNA rhythm CRC32 mismatch", {}, {}};
    }
    auto& m = song.metadata;
    bool unbounded = std::holds_alternative<UnboundedLoops>(o.loops) && !o.limit_ticks;
    std::optional<uint64_t> loops;
    if (auto* requested = std::get_if<std::optional<uint64_t>>(&o.loops))
        loops = *requested;
    else if (std::holds_alternative<AutomaticLoops>(o.loops)) {
        int base = m.loop_base < 128 ? m.loop_base : int(m.loop_base) - 256;
        int passes = (m.loop_modifier ? m.loop_modifier : 16) / 16;
        loops = song.loop ? std::max(0, passes - base - 1) : 0;
    }
    if (o.rate < 8000 || o.rate > 192000 || !std::isfinite(o.fade_seconds) || o.fade_seconds < 0 ||
        (!program && !loops && (!song.loop || (!o.limit_ticks && !unbounded))) || (unbounded && o.fade_seconds != 0))
        return Diagnostic{ErrorCode::invalid_input, "invalid output rate, fade or unbounded loop", {}, {}};
    const double master = file_master(m);
    auto ticks = song.ticks;
    if (loops) {
        auto end = end_after(song, *loops);
        if (!end)
            return Diagnostic{ErrorCode::overflow, "loop duration overflow", {}, {}};
        ticks = *end;
    } else
        ticks = o.limit_ticks.value_or(UINT64_MAX);
    bool natural_end = loops && (!o.limit_ticks || *o.limit_ticks >= ticks);
    if (o.limit_ticks)
        ticks = std::min(ticks, *o.limit_ticks);
    auto length = unbounded ? std::optional<uint64_t>{UINT64_MAX} : frames_at({ticks}, o.rate);
    uint32_t tenths = 0;
    uint64_t fade_end = 0, fade_start = 0;
    if (program) {
        auto ceiling = [](uint64_t n, uint32_t rate, uint32_t divisor) -> std::optional<uint64_t> {
            uint32_t rem = 0;
            auto v = advance_ratio(n, rate, divisor, rem);
            if (!v || *v >= INT64_MAX)
                return {};
            return *v + (rem != 0);
        };
        const bool infinite = std::holds_alternative<UnboundedLoops>(o.loops);
        if (infinite) {
            ticks = o.limit_ticks.value_or(UINT64_MAX);
            length = fade_end = fade_start = UINT64_MAX;
        } else {
            Diagnostic overflow{ErrorCode::overflow, "program duration overflow", {}, {}};
            if (program->fade_ms > UINT64_MAX - program->body_ms)
                return overflow;
            auto total = program->body_ms + program->fade_ms;
            auto whole = advance_ratio(total, 441, 10, tenths);
            auto start = ceiling(program->body_ms, o.rate, 1000);
            length = ceiling(total, o.rate, 1000);
            if (!whole || *whole == UINT64_MAX || !start || !length)
                return overflow;
            ticks = *whole + (tenths != 0);
            fade_start = *start;
            fade_end = *length;
        }
        if (o.limit_ticks && (infinite || *o.limit_ticks < ticks)) {
            ticks = *o.limit_ticks;
            tenths = 0;
            length = ceiling(ticks, o.rate, 44100);
        }
        natural_end = false;
    }
    if (!length || (!unbounded && *length > INT64_MAX))
        return Diagnostic{ErrorCode::overflow, "output length overflow", {}, {}};
    Renderer r;
    r.state = std::make_unique<State>(song, o, ticks, *length, loops);
    r.state->natural_end = natural_end;
    if (program) {
        r.state->scheduler.reset();
        r.state->machine = std::move(program->machine);
        if (program->synchronous)
            r.state->synchronous = program->synchronous->chip;
        r.state->tenths = tenths;
        r.state->fade_end = fade_end;
        r.state->fade = fade_end - fade_start;
    }
    for (auto& [id, core] : o.choices.cli.chip)
        if (std::ranges::none_of(song.chips, [&](auto& c) { return c.chip.id == id; }))
            return Diagnostic{ErrorCode::invalid_input, "requested chip not present", {}, {}};
    for (auto& [key, core] : o.choices.cli.instance)
        if (std::ranges::none_of(song.chips, [&](auto& c) { return c.chip == key; }))
            return Diagnostic{ErrorCode::invalid_input, "requested instance not present", {}, key};
    for (auto& v : m.volumes)
        if (std::ranges::none_of(song.chips, [&](auto& c) { return v.chip == c.chip; })) {
            Diagnostic error{ErrorCode::unsupported, "volume for absent chip", FilePosition{v.offset},
                             v.chip};
            if (song.mode == Mode::strict)
                return error;
            r.state->warnings.push_back(error);
        }
    // keep both source keys for observers, but clock and mix one physical PSG.
    constexpr ChipKey tone{ChipId::sn76489, 0}, noise{ChipId::sn76489, 1};
    uint64_t paired_caps = 0;
    auto psg = std::ranges::find(song.chips, tone, &ChipRequirement::chip);
    if (psg != song.chips.end() && psg->variant == Variant(VGM_VARIANT_T6W28)) {
        const auto* first = o.choices.requested(tone);
        const auto* second = o.choices.requested(noise);
        // Explicit legacy cores retain the independent instance contract.
        if (!first || !second || first->value == "mame.t6w28" || second->value == "mame.t6w28") {
            if ((!first != !second) || (first && *first != *second))
                return Diagnostic{ErrorCode::invalid_input, "T6W28 requires matching core choices", {}, tone};
            auto other = std::ranges::find(song.chips, noise, &ChipRequirement::chip);
            if (other == song.chips.end() || other->variant != psg->variant || other->clock_hz != psg->clock_hz)
                return Diagnostic{ErrorCode::invalid_input, "T6W28 requires matching paired ports", {}, tone};
            r.state->t6w28 = true;
            paired_caps = other->required_caps | VGM_CAP_PORT;
        }
    }
    if (r.state->t6w28 && (o.gain.contains(noise) ||
                           std::ranges::find(m.volumes, noise, &Volume::chip) != m.volumes.end()))
        return Diagnostic{ErrorCode::invalid_input, "T6W28 gain applies to SN76489:0 only", {}, noise};
    for (auto& req : song.chips) {
        auto key = req.chip;
        if (r.state->t6w28 && key == noise)
            continue;
        if (r.state->synchronous == key) {
            if (o.choices.requested(key))
                return Diagnostic{ErrorCode::unsupported, "synchronous device cannot be replaced", {}, key};
            const auto& f = program->synchronous->format;
            const auto num = f.rate_num, den = f.rate_den;
            const auto* roles = f.channel_roles;
            if (!den || den > UINT32_MAX || num > UINT32_MAX || num < 1000 * den || num > 1000000 * den ||
                !((f.channels == 1 && roles[0] == VGM_OUTPUT_MONO) ||
                  (f.channels == 2 && roles[0] == VGM_OUTPUT_LEFT && roles[1] == VGM_OUTPUT_RIGHT)))
                return Diagnostic{ErrorCode::unsupported, "unsupported synchronous PCM format", {}, key};
            double gain = o.gain.contains(key) ? o.gain.at(key) : 1.;
            if (!std::isfinite(gain) || gain < 0)
                return Diagnostic{ErrorCode::invalid_input, "invalid chip gain", {}, key};
            const auto level = program->file_gains.find(key);
            const double file_gain = level == program->file_gains.end() ? 1. : level->second;
            if (!std::isfinite(gain * file_gain))
                return Diagnostic{ErrorCode::overflow, "non-finite synchronous gain", {}, key};
            auto& track = r.state->tracks.emplace(key, Track{Core{}, file_gain, 1., {gain}, gain, gain, num, den})
                              .first->second;
            track.core.format = f;
            track.monitor = r.state->machine->monitor();
            if (track.monitor) {
                for (const auto& v : track.monitor->info()) {
                    track.voices.push_back({v.voice_id,v.kind,v.group,v.capabilities,v.name});
                    track.peak_list.push_back({sizeof(vgm_peak_info_v1),v.voice_id,
                                               track.monitor->peak_path(),(1u << f.channels)-1,
                                               {roles[0],f.channels == 2 ? roles[1] : 0u},v.name});
                }
            }
            r.state->info.push_back({key, req.variant, {}, {}, {}, {}, Selection::automatic, false,
                                     req.clock_hz, 0, 0, num, den, f.channels});
            if (auto err = track.setup_converter(o.quality, o.rate, key))
                return *err;
            continue;
        }
        uint64_t flags = m.feedback | (uint64_t(m.shift) << 16) | (uint64_t(m.sn_flags) << 24);
        vgm_config_option_v1 options[] = {
            {sizeof(vgm_config_option_v1), VGM_CONFIG_VGM_VERSION, 0, 0, m.version},
            {sizeof(vgm_config_option_v1), VGM_CONFIG_CHIP_FLAGS, flags == 0x100009 ? 0u : 1u, 0, flags}};
        if (key.id == ChipId::okim6258 || key.id == ChipId::okim6295) {
            options[1].value = key.id == ChipId::okim6258 ? m.oki_flags : m.clocks[VGM_CHIP_OKIM6295] >> 31;
            options[1].flags = options[1].value ? VGM_OPTION_REQUIRED : 0;
        } else if (key.id == ChipId::msm5205) {
            options[1].value = m.msm5205_flags;
            options[1].flags = VGM_OPTION_REQUIRED;
        } else if (key.id == ChipId::es5505) {
            options[1].value = m.es5506_channels;
            options[1].flags = VGM_OPTION_REQUIRED;
            if (!options[1].value || options[1].value > (req.variant == Variant::alternate ? 6u : 4u)) {
                Diagnostic error{ErrorCode::unsupported, "invalid ES550x channel count", FilePosition{0xd5}, key};
                if (song.mode == Mode::strict || options[1].value)
                    return error;
                error.message += "; using 1";
                r.state->warnings.push_back(error);
                options[1].value = 1;
            }
        } else if (key.id == ChipId::es5503) {
            options[1].value = m.es5503_channels;
            options[1].flags = VGM_OPTION_REQUIRED;
            if (!options[1].value || options[1].value > 8) {
                Diagnostic error{ErrorCode::unsupported, "invalid ES5503 channel count", FilePosition{0xd4}, key};
                if (song.mode == Mode::strict || options[1].value)
                    return error;
                error.message += "; using 2";
                r.state->warnings.push_back(error);
                options[1].value = 2;
            }
        } else if (key.id == ChipId::c352) {
            options[1].value = 4u * m.c352_divider;
            options[1].flags = VGM_OPTION_REQUIRED;
            if (!options[1].value) {
                Diagnostic error{ErrorCode::unsupported, "missing C352 divider", FilePosition{0xd6}, key};
                if (song.mode == Mode::strict)
                    return error;
                error.message += "; using 288";
                r.state->warnings.push_back(error);
                options[1].value = 288;
            }
        } else if (key.id == ChipId::k054539) {
            options[1].value = m.k054539_flags;
            options[1].flags = m.k054539_flags ? VGM_OPTION_REQUIRED : 0;
        } else if (key.id == ChipId::sega_pcm) {
            options[1].value = m.sega_interface;
            options[1].flags = m.sega_interface ? VGM_OPTION_REQUIRED : 0;
        } else if (key.id == ChipId::ym2203 || key.id == ChipId::ym2608 || key.id == ChipId::ay8910) {
            options[1].value = key.id == ChipId::ym2203   ? m.ym2203_flags
                               : key.id == ChipId::ym2608 ? m.ym2608_flags
                                                          : m.ay_flags;
            if (song.s98 && key.id == ChipId::ay8910 && req.variant == Variant(VGM_VARIANT_YM2149))
                options[1].value = 0x10;
            options[1].flags = options[1].value ? VGM_OPTION_REQUIRED : 0;
        }
        auto request = req;
        unsigned pan = song.s98 ? song.s98->pan[static_cast<size_t>(key.id) * 2 + key.instance] : 0;
        if (key == tone)
            request.required_caps |= paired_caps;
        const bool external_opl4 = key.id == ChipId::ymf278b && !o.opl4_rom.empty();
        const auto ram = r.state->machine && key == ChipKey{ChipId::ym2608,0}
                             ? r.state->machine->opna_ram() : std::span<const uint8_t>{};
        if (!ram.empty())
            request.required_caps |= VGM_CAP_RAM;
        if (external_opl4 || (key.id == ChipId::ym2608 && !o.opna_rhythm.empty()))
            request.required_caps |= VGM_CAP_ROM;
        const std::span<const vgm_config_option_v1> config{
                             options, key.id == ChipId::sn76489 || key.id == ChipId::sega_pcm ||
                                              key.id == ChipId::okim6258 || key.id == ChipId::okim6295 ||
                                              key.id == ChipId::es5503 || key.id == ChipId::es5505 ||
                                              key.id == ChipId::c352 || key.id == ChipId::msm5205 ||
                                              key.id == ChipId::k054539 || key.id == ChipId::ym2203 ||
                                              key.id == ChipId::ym2608 || key.id == ChipId::ay8910
                                          ? 2u
                                          : 1u};
        // An optional program device may never be accessed. Defer absence only,
        // never a failed creation or a requested core that could not be found.
        if (program && program->optional_chip == key && !o.choices.requested(key) &&
            std::ranges::none_of(registry.factories(), [&](const auto& f) {
                const auto& d = f.descriptor;
                return !f.module && std::ranges::any_of(std::span(d.support, d.support_count),
                    [&](const auto& s) { return s.chip_id == uint32_t(key.id); });
            }))
            continue;
        auto selection = registry.create(request, o.choices, config);
        if (pan && key.id == ChipId::ay8910 && song.mode == Mode::compatibility) {
            if (auto* d = std::get_if<Diagnostic>(&selection); d && d->code == ErrorCode::unsupported) {
                request.required_caps &= ~VGM_CAP_STEREO_MASK;
                selection = registry.create(request, o.choices, config);
                pan = 0;
                if (!std::holds_alternative<Diagnostic>(selection))
                    r.state->warnings.push_back({ErrorCode::unsupported, "ignored unsupported S98 PSG PAN", {}, key});
            }
        }
        if (auto* d = std::get_if<Diagnostic>(&selection)) {
            if (!program && song.mode == Mode::compatibility && d->code == ErrorCode::unsupported &&
                !external_opl4 && !o.choices.requested(key)) {
                r.state->warnings.push_back(*d);
                continue;
            }
            return *d;
        }
        auto& core = std::get<Core>(selection);
        auto& f = core.format;
        auto gcd = std::gcd(f.rate_num, f.rate_den);
        auto num = f.rate_num / gcd, den = f.rate_den / gcd;
        auto* role = f.channel_roles;
        bool mono = f.channels == 1 && role[0] == VGM_OUTPUT_MONO;
        bool stereo = f.channels == 2 && ((role[0] == VGM_OUTPUT_LEFT && role[1] == VGM_OUTPUT_RIGHT) ||
                                          (role[0] == VGM_OUTPUT_RIGHT && role[1] == VGM_OUTPUT_LEFT));
        auto roles = std::span(role, f.channels);
        bool split =
            std::ranges::all_of(roles, [](auto v) { return v >= VGM_OUTPUT_FM && v <= VGM_OUTPUT_ADPCM_B; });
        bool buses =
            f.channels >= 3 &&
            std::ranges::all_of(roles,
                                [](auto v) {
                                    return v == VGM_OUTPUT_LEFT || v == VGM_OUTPUT_RIGHT ||
                                           v == VGM_OUTPUT_SSG;
                                }) &&
            std::ranges::count(roles, VGM_OUTPUT_LEFT) > 0 &&
            std::ranges::count(roles, VGM_OUTPUT_LEFT) == std::ranges::count(roles, VGM_OUTPUT_RIGHT);
        if ((!mono && !stereo && !split && !buses) || num > UINT32_MAX || den > UINT32_MAX ||
            num < 1000 * den || num > 1000000 * den)
            return Diagnostic{ErrorCode::unsupported, "unsupported native rate or routing", {}, key};
        if (!unbounded && ticks / 44100 > (UINT64_MAX - 1000001) / (num / den + 1))
            return Diagnostic{ErrorCode::overflow, "native length overflow", {}, key};
        auto gain = o.gain.contains(key) ? o.gain.at(key) : 1.;
        if (!std::isfinite(gain) || gain < 0)
            return Diagnostic{ErrorCode::invalid_input, "invalid chip gain", {}, key};
        FileLevel main, paired;
        if (program) {
            if (auto it = program->file_gains.find(key); it != program->file_gains.end())
                main.gain = it->second;
        }
        for (auto& v : m.volumes) {
            if (v.chip != key)
                continue;
            if (v.paired && std::ranges::find(roles, VGM_OUTPUT_SSG) == roles.end()) {
                Diagnostic error{ErrorCode::unsupported, "paired SSG output unavailable",
                                 FilePosition{v.offset}, key};
                if (song.mode == Mode::strict)
                    return error;
                r.state->warnings.push_back(error);
                continue;
            }
            (v.paired ? paired : main).apply(v);
        }
        const double main_level = main.gain * master, file_paired = paired.gain * master;
        const auto& descriptor = core.factory.descriptor;
        const std::string_view core_id = descriptor.core_id;
        const bool builtin_opn = !core.factory.module && (core_id == "ymfm.opn" || core_id == "ymfm.opna");
        const double paired_level = builtin_opn
            ? builtin_paired_level(song, key.id, main_level, file_paired)
            : file_paired;
        if (!std::isfinite(file_paired) || !std::isfinite(gain * main_level) ||
            !std::isfinite(gain * paired_level))
            return Diagnostic{ErrorCode::overflow, "volume overflow", {}, key};
        auto& warnings = r.state->warnings;
        if (paired_level != file_paired)
            warnings.push_back({ErrorCode::unsupported,
                                main_level == 0 ? "compatibility: preserving SSG-only level with main muted"
                                : paired_level == main_level * 0.25 ? "compatibility: setting built-in SSG gain to 25% of main"
                                                                   : "compatibility: setting built-in SSG gain to 50% of main",
                                {}, key});
        warnings.insert(warnings.end(), core.warnings.begin(), core.warnings.end());
#ifdef VGM_CORE_OKIM6258
        if (key.id == ChipId::okim6258) {
            auto mode = oki_wait_mode(song, req);
            if (mode != Oki6258Wait::none && enable_okim6258_wait(core, mode))
                warnings.push_back({ErrorCode::unsupported,
                                    mode == Oki6258Wait::stream
                                        ? "OKIM6258 compatibility: bounded wait for DAC stream data"
                                        : "OKIM6258 compatibility: waiting up to 23 native frames for direct data",
                                    {}, key});
        }
#endif
#ifdef VGM_CORE_MSM5232
        if (key.id == ChipId::msm5232 && song.mode == Mode::compatibility &&
            enable_msm5232_compatibility(core))
            warnings.push_back({ErrorCode::unsupported,
                                "MSM5232 compatibility: enabling repeated percussive attacks and noise at pitch 0x5F",
                                {}, key});
#endif
#ifdef VGM_CORE_MSM5205
        if (key.id == ChipId::msm5205 && song.mode == Mode::compatibility &&
            req.variant == Variant::standard && req.clock_hz == 1536000 && m.msm5205_flags == 6 &&
            pc_engine_data(song, key) && enable_msm5205_write_sync(core))
            warnings.push_back({ErrorCode::unsupported,
                                "MSM5205 compatibility: synchronizing ADPCM to PC Engine DATA writes",
                                {}, key});
#endif
        const bool opll = needs_opll_melody(key, descriptor.core_id);
        if (opll)
            request.required_caps |= VGM_CAP_ROM;
        auto support = std::ranges::find_if(std::span(descriptor.support, descriptor.support_count),
            [&](const auto& item) {
                return item.chip_id == uint32_t(key.id) && item.variant == uint32_t(req.variant) &&
                       (item.capabilities & request.required_caps) == request.required_caps;
            });
        const auto& choices = o.choices;
        auto method = choices.cli.instance.contains(key) ? Selection::cli_instance
                    : choices.config.instance.contains(key) ? Selection::config_instance
                    : choices.cli.chip.contains(key.id) ? Selection::cli_chip
                    : choices.config.chip.contains(key.id) ? Selection::config_chip
                    : Selection::automatic;
        r.state->info.push_back({key, req.variant, descriptor.core_id, descriptor.version,
                                 descriptor.upstream_revision, descriptor.license_spdx, method,
                                 bool(core.factory.module), req.clock_hz, request.required_caps,
                                 support->capabilities, f.rate_num, f.rate_den, f.channels});
        auto& track =
            r.state->tracks
                .emplace(key, Track{std::move(core), main_level, paired_level, {gain}, gain, gain, num, den})
                .first->second;
        if (pan && key.id == ChipId::ay8910)
            track.ay_pan = static_cast<uint8_t>(pan);
        else if (pan && key.id == ChipId::ym2203) {
            if (builtin_opn) {
                // ymfm.opn exposes FM, then SSG A/B/C. The file orders FM last.
                for (unsigned ch = 0; ch < 4; ++ch)
                    track.mute[ch] = static_cast<uint8_t>((pan >> (2 * ((ch + 3) % 4))) & 3);
            } else {
                Diagnostic d{ErrorCode::unsupported, "unknown S98 YM2203 PAN routing", {}, key};
                if (song.mode == Mode::strict)
                    return d;
                warnings.push_back(d);
            }
        } else if (pan)
            track.mute.fill(static_cast<uint8_t>(pan));
        if (key.id == ChipId::pokey && song.mode == Mode::compatibility && !writes_pokey_skctl(song, key)) {
            track.initialize_pokey = true;
            warnings.push_back({ErrorCode::invalid_input,
                                "POKEY compatibility: no SKCTL write, initializing SKCTL to 0x03", {}, key});
        }
        track.asic219 = key.id == ChipId::c140 && req.variant == Variant::second_alternate;
        track.upd_slave = key.id == ChipId::upd7759 && req.variant == Variant::alternate;
        if (opll) {
            const bool vrc7 = req.variant == Variant(VGM_VARIANT_VRC7);
            const auto& bank = vrc7 ? o.vrc7_melody : o.opll_melody;
            if (!bank.empty() && bank.size() != 120)
                return Diagnostic{ErrorCode::invalid_input,
                                  vrc7 ? "VRC7 requires 120 bytes in vrc7_melody"
                                       : "YM2413 requires 120 bytes in opll_melody", {}, key};
            if (!o.opll_rhythm.empty()) {
                if (vrc7 || o.opll_rhythm.size() != 24)
                    return Diagnostic{ErrorCode::invalid_input, "YM2413 requires 24 rhythm bytes", {}, key};
                track.opll_rhythm = o.opll_rhythm;
            } else if (!vrc7) {
                track.default_rhythm = true;
                static_assert(sizeof(original::ym2413_rhythm) == 24);
                track.opll_rhythm.assign(std::begin(original::ym2413_rhythm), std::end(original::ym2413_rhythm));
            }
            if (bank.empty()) {
                static_assert(sizeof(original::vrc7_melody) == 120 && sizeof(original::ym2413_melody) == 120);
                const auto& preset = vrc7 ? original::vrc7_melody : original::ym2413_melody;
                track.melody.assign(std::begin(preset), std::end(preset));
            } else {
                track.melody = bank;
            }
            track.custom_melody = bank.empty() || o.custom_melody;
        }
        track.s98_opna = song.s98 && key.id == ChipId::ym2608;
        track.fmp_opna = program && program->fmp_opna && key.id == ChipId::ym2608;
        track.opna_ram = ram;
        track.mdx_opm = program && program->mdx_opm_retrigger && key.id == ChipId::ym2151;
        if (auto err = track.restore(key, r.state->rhythm, r.state->opl4_rom))
            return *err;
        if (auto err = track.setup_converter(o.quality, o.rate, key))
            return *err;
    }
    if (song.s98 && r.state->tracks.empty())
        return Diagnostic{ErrorCode::unsupported, "no playable S98 devices", {}, {}};
    if (!program && !*length)
        if (auto error = r.state->fill())
            return *error;
#ifdef VGM_ENABLE_PSF1
    if (r.state->synchronous && r.state->tracks.size() == 1) {
        auto* psx = dynamic_cast<psx::Console*>(r.state->machine.get());
        const auto slots = psx ? psx->image.seek_slots() : 0;
        if (slots) {
            r.state->console = psx;
            r.state->slots = slots;
            r.state->warning_start = r.state->warnings.size();
            r.state->schedule_capture();
        }
    }
#endif
    return r;
}
Result<std::span<const VoiceInfo>> Renderer::voices(ChipKey key) {
    auto it = state->tracks.find(key);
    if (it == state->tracks.end())
        return Diagnostic{ErrorCode::invalid_input, "unknown track", {}, key};
    auto& t = it->second;
    if (t.monitor)
        return std::span<const VoiceInfo>(t.voices);
    if (state->synchronous == key)
        return Diagnostic{ErrorCode::unsupported, "no synchronous voice extension", {}, key};
    if (t.voice_api)
        return std::span<const VoiceInfo>(t.voices);
    const void* table{};
    auto rc = t.core.query_extension(VGM_EXT_VOICE, 1, 0, &table);
    if (rc == VGM_UNSUPPORTED)
        return Diagnostic{ErrorCode::unsupported, "no voice extension", {}, key};
    const auto* api = static_cast<const vgm_voice_api_v1*>(table);
    Diagnostic bad{ErrorCode::core_failure, "invalid voice extension", {}, key};
    if (rc != VGM_OK || api->struct_size < sizeof(*api) || api->major != 1 || api->reserved ||
        !api->count || !api->info)
        return bad;
    auto* instance = t.core.instance.get();
    std::vector<VoiceInfo> list;
    auto count = api->count(instance);
    for (uint32_t i = 0; i < count; ++i) {
        vgm_voice_info_v1 v{};
        v.struct_size = sizeof(v);
        if (api->info(instance, i, &v) != VGM_OK || v.struct_size != sizeof(v) || !v.name || !*v.name ||
            std::ranges::find(list, v.voice_id, &VoiceInfo::id) != list.end() ||
            ((v.capabilities & VGM_VOICE_INFO_STATE) && !api->state))
            return bad;
        uint32_t mute{};
        if ((v.capabilities & VGM_VOICE_INFO_MUTE) && (!api->get_mute || !api->set_mute ||
            api->get_mute(instance, v.voice_id, &mute) != VGM_OK || mute > 1))
            return bad;
        list.push_back({v.voice_id, v.kind, v.group, v.capabilities, v.name, bool(mute)});
    }
    t.voices = std::move(list);
    t.voice_api = api;
    return std::span<const VoiceInfo>(t.voices);
}
Result<vgm_voice_state_v1> Renderer::voice_state(ChipKey key, uint32_t id) {
    auto result = voices(key);
    if (auto* d = std::get_if<Diagnostic>(&result))
        return *d;
    auto& t = state->tracks.at(key);
    auto v = std::ranges::find(t.voices, id, &VoiceInfo::id);
    if (v == t.voices.end())
        return Diagnostic{ErrorCode::invalid_input, "unknown voice ID", {}, key};
    if (!(v->capabilities & VGM_VOICE_INFO_STATE))
        return Diagnostic{ErrorCode::unsupported, "voice state unavailable", {}, key};
    if (t.monitor)
        return t.monitor->state(id);
    vgm_voice_state_v1 s{};
    s.struct_size = sizeof(s);
    if (t.voice_api->state(t.core.instance.get(), id, &s) != VGM_OK || s.struct_size != sizeof(s) ||
        s.time.reserved || ((s.valid_fields & VGM_VOICE_FREQUENCY) &&
            (!std::isfinite(s.frequency_hz) || s.frequency_hz < 0)) ||
        ((s.valid_fields & VGM_VOICE_ACTIVE) && s.active > 1) ||
        ((s.valid_fields & VGM_VOICE_KEY_ON) && s.key_on > 1) ||
        ((s.valid_fields & VGM_VOICE_PAN) && s.pan_mask > 3))
        return Diagnostic{ErrorCode::core_failure, "invalid voice state", {}, key};
    return s;
}
uint64_t Renderer::playback_generation() const { return state->generation; }
vgm_status Renderer::peak_info(ChipKey key, std::span<const vgm_peak_info_v1>& out) {
    auto it = state->tracks.find(key);
    if (it == state->tracks.end())
        return VGM_INVALID_ARGUMENT;
    auto& t = it->second;
    if (t.monitor) {
        out = t.peak_list;
        return VGM_OK;
    }
    if (state->synchronous == key)
        return VGM_UNSUPPORTED;
    if (!t.peak_api) {
        const void* raw{};
        auto rc = t.core.query_extension(VGM_EXT_VOICE_PEAK, 1, 0, &raw);
        if (rc != VGM_OK)
            return rc;
        auto* a = static_cast<const vgm_peak_api_v1*>(raw);
        if (a->struct_size < sizeof(*a) || a->major != 1 || a->reserved ||
            !a->count || !a->info || !a->enable || !a->read || !a->clear)
            return VGM_CORE_ERROR;
        auto* v = t.core.instance.get();
        uint32_t count{};
        rc = a->count(v, &count);
        if (rc != VGM_OK)
            return rc;
        std::vector<vgm_peak_info_v1> list;
        auto& format = t.core.format;
        for (uint32_t i = 0; i < count; ++i) {
            vgm_peak_info_v1 info{};
            info.struct_size = sizeof(info);
            rc = a->info(v, i, &info);
            if (rc != VGM_OK)
                return rc;
            if (info.struct_size != sizeof(info) || !info.name || !*info.name || info.path > VGM_PEAK_DRY_ONLY ||
                !info.bus_mask || info.bus_mask >> format.channels ||
                std::ranges::find(list, info.voice_id, &vgm_peak_info_v1::voice_id) != list.end())
                return VGM_CORE_ERROR;
            if (!std::equal(format.channel_roles, format.channel_roles + format.channels, info.channel_roles))
                return VGM_CORE_ERROR;
            std::fill(info.channel_roles + format.channels, std::end(info.channel_roles), VGM_OUTPUT_UNUSED);
            list.push_back(info);
        }
        t.peak_list = std::move(list);
        t.peak_api = a;
    }
    out = t.peak_list;
    return VGM_OK;
}
vgm_status Renderer::enable_peaks(ChipKey key, bool enabled) {
    if (!state->peak_ready)
        return VGM_FAILED_INSTANCE;
    std::span<const vgm_peak_info_v1> list;
    auto rc = peak_info(key, list);
    if (rc != VGM_OK)
        return rc;
    auto& t = state->tracks.at(key);
    if (t.measuring == enabled)
        return t.peak_status;
    if (t.monitor) {
        t.measuring = enabled;
        return t.reset_peaks();
    }
    rc = t.peak_api->enable(t.core.instance.get(), enabled);
    if (rc == VGM_OK) {
        t.measuring = enabled;
        t.peak_begin = t.expected;
        t.peak_status = VGM_OK;
    }
    return rc;
}
vgm_status Renderer::clear_peaks(ChipKey key) {
    if (!state->peak_ready)
        return VGM_FAILED_INSTANCE;
    std::span<const vgm_peak_info_v1> list;
    auto rc = peak_info(key, list);
    if (rc != VGM_OK)
        return rc;
    auto& t = state->tracks.at(key);
    return t.reset_peaks();
}
vgm_status Renderer::voice_peak(ChipKey key, uint32_t id, vgm_voice_peak_v1& out) {
    std::span<const vgm_peak_info_v1> list;
    auto rc = peak_info(key, list);
    if (rc != VGM_OK)
        return rc;
    auto& t = state->tracks.at(key);
    auto info = std::ranges::find(list, id, &vgm_peak_info_v1::voice_id);
    if (info == list.end())
        return VGM_INVALID_ARGUMENT;
    if (!state->peak_ready)
        return VGM_FAILED_INSTANCE;
    if (t.peak_status != VGM_OK)
        return t.peak_status;
    vgm_voice_peak_v1 p{};
    p.struct_size = sizeof(p);
    if (t.monitor) {
        p.end = t.expected;
        if (t.measuring && t.monitor->skipped_first())
            p.flags = VGM_PEAK_SKIPPED_FIRST;
        p.begin = t.measuring ? t.peak_begin + p.flags : p.end;
        p.state = !t.measuring ? VGM_PEAK_DISABLED :
                  p.begin == p.end ? VGM_PEAK_EMPTY : VGM_PEAK_VALID;
        if (p.state == VGM_PEAK_VALID) {
            p.valid_mask = info->bus_mask;
            for (unsigned bus = 0; bus < t.core.format.channels; ++bus)
                p.peak[bus] = t.monitor->peak(id,bus);
        }
    } else
        rc = t.peak_api->read(t.core.instance.get(), id, &p);
    if (rc != VGM_OK)
        return rc;
    // expected excludes the synthetic silence inserted for a sub-frame song.
    if (p.struct_size != sizeof(p) || p.end != t.expected || p.begin > p.end ||
        p.flags > VGM_PEAK_SKIPPED_FIRST || p.state > VGM_PEAK_UNAVAILABLE ||
        (p.state == VGM_PEAK_DISABLED) == t.measuring ||
        (!t.measuring && (p.begin != p.end || p.flags)) ||
        (t.measuring && (p.begin < t.peak_begin || p.begin - t.peak_begin != p.flags ||
                         (p.state == VGM_PEAK_EMPTY) != (p.begin == p.end))) ||
        (p.state == VGM_PEAK_VALID) != (p.valid_mask != 0) || (p.valid_mask & ~info->bus_mask))
        return VGM_CORE_ERROR;
    for (unsigned i = 0; i < VGM_MAX_CHANNELS; ++i) {
        if (!(p.valid_mask & (1u << i)))
            p.peak[i] = 0;
        else if (!std::isfinite(p.peak[i]) || p.peak[i] < 0)
            return VGM_CORE_ERROR;
    }
    out = p;
    return VGM_OK;
}
vgm_status Renderer::pcm_state(ChipKey key, uint32_t id, vgm_pcm_voice_state_v1& out) {
    auto it = state->tracks.find(key);
    if (it == state->tracks.end())
        return VGM_INVALID_ARGUMENT;
    auto& t = it->second;
    if (state->synchronous == key) {
        if (!t.monitor)
            return VGM_UNSUPPORTED;
        return t.monitor->pcm_state(id, out);
    }
    if (!t.pcm_api) {
        const void* table{};
        auto rc = t.core.query_extension(VGM_EXT_PCM_VOICE, 1, 0, &table);
        if (rc != VGM_OK)
            return rc;
        auto api = static_cast<const vgm_pcm_voice_api_v1*>(table);
        if (api->struct_size < sizeof(*api) || api->major != 1 || api->reserved || !api->state || !api->copy)
            return VGM_CORE_ERROR;
        auto list = voices(key);
        if (std::holds_alternative<Diagnostic>(list))
            return VGM_CORE_ERROR;
        t.pcm_api = api;
    }
    if (std::ranges::find(t.voices, id, &VoiceInfo::id) == t.voices.end())
        return VGM_INVALID_ARGUMENT;
    out = {};
    out.struct_size = sizeof(out);
    out.voice.struct_size = sizeof(out.voice);
    auto rc = t.pcm_api->state(t.core.instance.get(), id, &out);
    if (rc != VGM_OK)
        return rc;
    auto& v = out.voice;
    if (out.struct_size != sizeof(out) || out.voice_id != id || v.struct_size != sizeof(v) || v.time.reserved ||
        ((v.valid_fields & VGM_VOICE_ACTIVE) && v.active > 1) ||
        ((v.valid_fields & VGM_VOICE_KEY_ON) && v.key_on > 1) ||
        ((v.valid_fields & VGM_VOICE_PAN) && v.pan_mask > 3) ||
        ((v.valid_fields & VGM_VOICE_FREQUENCY) && (!std::isfinite(v.frequency_hz) || v.frequency_hz < 0)) ||
        ((out.valid_fields & VGM_PCM_SPEED) && (!std::isfinite(out.speed) || out.speed < 0)) ||
        ((out.valid_fields & VGM_PCM_COMPLETE) &&
         (!(out.valid_fields & VGM_PCM_RANGE) || !out.length || out.length > UINT64_MAX - out.origin ||
          out.format < VGM_PCM_SIGNED_8 || out.format > VGM_PCM_MULTIPCM_12)))
        return VGM_CORE_ERROR;
    return VGM_OK;
}
vgm_status Renderer::copy_samples(ChipKey key, uint32_t id, uint64_t offset, uint64_t count, int16_t* out) {
    auto it = state->tracks.find(key);
    if (!out || !count || count > PTRDIFF_MAX / sizeof(*out) || offset > UINT64_MAX - count ||
        it == state->tracks.end() || (!it->second.pcm_api && !it->second.monitor) ||
        std::ranges::find(it->second.voices, id, &VoiceInfo::id) == it->second.voices.end())
        return VGM_INVALID_ARGUMENT;
    auto& t = it->second;
    if (t.monitor)
        return t.monitor->copy_samples(id, offset, {out, size_t(count)});
    return t.pcm_api->copy(t.core.instance.get(), id, offset, count, out);
}
Status Renderer::set_voice_mute(ChipKey key, uint32_t id, bool value) {
    return control_voice(key, id, value, false);
}
Status Renderer::set_voice_solo(ChipKey key, uint32_t id, bool value) {
    return control_voice(key, id, value, true);
}
Status Renderer::control_voice(ChipKey key, uint32_t id, bool value, bool solo) {
    auto result = voices(key);
    if (auto* d = std::get_if<Diagnostic>(&result))
        return *d;
    auto& t = state->tracks.at(key);
    auto v = std::ranges::find(t.voices, id, &VoiceInfo::id);
    if (v == t.voices.end())
        return Diagnostic{ErrorCode::invalid_input, "unknown voice ID", {}, key};
    if (!(v->capabilities & VGM_VOICE_INFO_MUTE) ||
        (solo && !std::ranges::all_of(t.voices, [](auto& x){ return x.capabilities & VGM_VOICE_INFO_MUTE; })))
        return Diagnostic{ErrorCode::unsupported, "voice control unavailable", {}, key};
    auto& setting = solo ? v->solo : v->mute;
    if (setting != value)
        state->invalidate();
    setting = value;
    return t.apply_voices(key);
}
Result<TrackMix> Renderer::track_mix(ChipKey key) const {
    auto it = state->tracks.find(key);
    if (it == state->tracks.end())
        return Diagnostic{ErrorCode::invalid_input, "unknown track", {}, key};
    return it->second.settings;
}
Status Renderer::set_track_gain(ChipKey key, double gain) {
    auto it = state->tracks.find(key);
    if (it == state->tracks.end() || gain < 0 || !std::isfinite(gain) ||
        !std::isfinite(gain * it->second.gain) || !std::isfinite(gain * it->second.paired_gain))
        return Diagnostic{ErrorCode::invalid_input, "invalid track or gain", {}, key};
    if (it->second.settings.gain != gain)
        state->invalidate();
    it->second.settings.gain = gain;
    state->update_mix();
    return {};
}
Status Renderer::set_track_mute(ChipKey key, bool value) {
    auto it = state->tracks.find(key);
    if (it == state->tracks.end())
        return Diagnostic{ErrorCode::invalid_input, "unknown track", {}, key};
    if (it->second.settings.mute != value)
        state->invalidate();
    it->second.settings.mute = value;
    state->update_mix();
    return {};
}
Status Renderer::set_track_solo(ChipKey key, bool value) {
    auto it = state->tracks.find(key);
    if (it == state->tracks.end())
        return Diagnostic{ErrorCode::invalid_input, "unknown track", {}, key};
    if (it->second.settings.solo != value)
        state->invalidate();
    it->second.settings.solo = value;
    state->update_mix();
    return {};
}
void Renderer::observe(OperationObserver callback, void* user) {
    if (state->observer != callback)
        state->invalidate();
    state->observer = callback;
    state->user = user;
}
Result<size_t> Renderer::pull(std::span<float> out) {
    return pull(out, {});
}
Result<size_t> Renderer::pull(std::span<float> out, std::span<const TrackTap> taps) {
    auto overlaps = [](std::span<float> a, std::span<float> b) {
        auto less = std::less<float*>{};
        return less(a.data(), b.data() + b.size()) && less(b.data(), a.data() + a.size());
    };
    for (size_t i = 0; i < taps.size(); ++i) {
        auto& tap = taps[i];
        if (!state->tracks.contains(tap.chip) || tap.samples.size() < out.size() ||
            (tap.point != TapPoint::before && tap.point != TapPoint::after) ||
            overlaps(out, tap.samples) ||
            std::ranges::any_of(taps.first(i), [&](const auto& prev) {
                return overlaps(prev.samples, tap.samples);
            }))
            return Diagnostic{ErrorCode::invalid_input, "invalid or overlapping track tap", {}, tap.chip};
    }
    if (out.size() < 2 || out.size() % 2)
        return Diagnostic{ErrorCode::invalid_input, "expected complete stereo frames", {}, {}};
    auto& s = *state;
    s.peak_ready = false;
    struct PullGuard {
        State& state;
        bool complete{};
        ~PullGuard() {
            if (!complete)
                state.invalidate();
        }
    } guard{s};
    auto need_samples = [](const auto& item) {
        const auto& t = item.second;
        return t.converter ? t.cursor == t.filtered.size() : t.received <= t.index + 1;
    };
    size_t n = 0;
    while (!out.empty() && s.position < s.frames) {
        while (s.elapsed < s.ticks && (s.elapsed == 0 || std::ranges::any_of(s.tracks, need_samples)))
            if (auto error = s.fill())
                return *error;
        double sum[2]{};
        for (auto& [key, t] : s.tracks) {
            if (t.converter && t.cursor == t.filtered.size())
                return Diagnostic{ErrorCode::core_failure, "short SRC output", {}, key};
            double track[2]{};
            t.mix(track, s.rate);
            for (unsigned ch = 0; ch < 2; ++ch)
                sum[ch] += track[ch] * t.current;
            for (auto& tap : taps) {
                if (tap.chip != key)
                    continue;
                for (unsigned ch = 0; ch < 2; ++ch) {
                    auto value = track[ch] * (tap.point == TapPoint::before ? 1. : t.current);
                    if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max())
                        return Diagnostic{ErrorCode::overflow, "non-finite tap", {}, key};
                    tap.samples[2 * n + ch] = float(value);
                }
            }
        }
        auto remaining = s.fade_end - s.position;
        double envelope = remaining > s.fade ? 1.
                          : s.fade == 1      ? 0.
                                             : double(remaining - 1) / double(s.fade - 1);
        for (double value : sum) {
            value *= envelope;
            value *= s.master_gain;
            if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<float>::max())
                return Diagnostic{ErrorCode::overflow, "non-finite mix", {}, {}};
            s.peak = std::max(s.peak, std::abs(value));
            out.front() = float(value);
            out = out.subspan(1);
        }
        s.position++;
#ifdef VGM_ENABLE_PSF1
        if (s.position == s.capture_at)
            s.capture();
#endif
        n++;
    }
    // Downsampling can consume the last output frame before the final input window.
    if (s.position == s.frames)
        while (s.elapsed < s.ticks)
            if (auto error = s.fill())
                return *error;
    guard.complete = true;
    s.peak_ready = !s.replay;
    return n;
}
} // namespace vgm
