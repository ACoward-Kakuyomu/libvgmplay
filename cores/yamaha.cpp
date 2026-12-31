// SPDX-License-Identifier: MIT
#include "native.hpp"
#include "../src/backend/s98_opna.hpp"
#include "../src/backend/mdx_opm.hpp"
#include <vgm/registry.hpp>
#include <ymfm_opm.h>
#include "opm_pitch.hpp"
#include "opn_voices.hpp"
#include <ymfm_opl.h>
#include <optional>
namespace vgm {
namespace {
using namespace ymfm;
struct ObservedOpm : ym2151 {
    using ym2151::ym2151;
    uint8_t keys[8]{};
    bool mdx_retrigger{};
    void observe_output(float* out, float (*peaks)[2]) { opm_observe(m_fm, out, peaks); }

    void observe_key(const vgm_write_v1& w) {
        if (w.address != 8)
            return;
        const unsigned ch = w.value & 7;
        const auto next = uint8_t((w.value >> 3) & 15);
        const unsigned released = keys[ch] & ~unsigned(next);
        if (mdx_retrigger && released)
            opm_latch_release(m_fm, ch, released);
        keys[ch] = next;
    }
    unsigned voice_count() const { return 8; }
    vgm_voice_info_v1 voice_info(unsigned id) const {
        static constexpr const char* names[] = {"FM 1", "FM 2", "FM 3", "FM 4", "FM 5", "FM 6", "FM 7", "FM 8"};
        return {sizeof(vgm_voice_info_v1), id, VGM_VOICE_FM, 0, VGM_VOICE_INFO_STATE, names[id]};
    }
    void voice_state(unsigned id, unsigned clock, vgm_voice_state_v1& s) {
        const auto& r = m_fm.regs();
        s.valid_fields = VGM_VOICE_ACTIVE | VGM_VOICE_KEY_ON | VGM_VOICE_PAN;
        s.key_on = keys[id] != 0;
        s.active = carrier_active(m_fm.debug_channel(id), r.ch_algorithm(id));
        s.pan_mask = r.ch_output_0(id) | (r.ch_output_1(id) << 1);
        if (id == 7 && r.noise_enable())
            return;
        s.valid_fields |= VGM_VOICE_FREQUENCY;
        s.frequency_hz = opm_frequency_hz(clock, r.ch_block_freq(id));
    }
};

template <class Engine> struct ObservedOpl : Engine {
    using Engine::Engine;
    static constexpr unsigned count = Engine::fm_engine::CHANNELS;
    unsigned voice_count() const { return count; }
    vgm_voice_info_v1 voice_info(unsigned id) const {
        static constexpr const char* names[] = {
            "FM 1", "FM 2", "FM 3", "FM 4", "FM 5", "FM 6", "FM 7", "FM 8", "FM 9",
            "FM 10", "FM 11", "FM 12", "FM 13", "FM 14", "FM 15", "FM 16", "FM 17", "FM 18"};
        return {sizeof(vgm_voice_info_v1), id, VGM_VOICE_FM, 0, VGM_VOICE_INFO_STATE, names[id]};
    }
    void voice_state(unsigned id, unsigned clock, vgm_voice_state_v1& s) {
        auto& fm = this->m_fm;
        const auto& r = fm.regs();
        // The channel pointers are remapped on the next FM tick. Use the
        // register mapping even immediately after a four-operator switch.
        typename std::remove_cvref_t<decltype(r)>::operator_mapping map;
        r.operator_map(map);
        const auto slots = map.chan[id];
        if ((slots & 255) == 255)
            return;
        auto off = fm.debug_channel(id)->choffs();
        s.valid_fields = VGM_VOICE_KEY_ON | VGM_VOICE_ACTIVE;
        if constexpr (count == 18) {
            s.valid_fields |= VGM_VOICE_PAN;
            s.pan_mask = (r.ch_output_0(off) | r.ch_output_2(off)) |
                         ((r.ch_output_1(off) | r.ch_output_3(off)) << 1);
        }
        const auto algorithm = r.ch_algorithm(off);
        unsigned carriers = (algorithm & 1) ? 3 : 2;
        if (r.rhythm_enable() && id >= 6 && id <= 8) {
            constexpr unsigned drums[] = {0x10, 0x09, 0x06};
            s.kind = VGM_VOICE_RHYTHM;
            s.key_on = (r.read(0xbd) & drums[id - 6]) != 0;
            carriers = id == 6 ? 2 : 3;
        } else {
            s.key_on = (r.read(uint16_t(0xb0 + off)) >> 5) & 1;
            if ((slots >> 24) != 255) {
                constexpr unsigned four_op[] = {8, 9, 10, 13};
                carriers = four_op[algorithm & 3];
            }
            const auto bf = r.ch_block_freq(off);
            if (bf & 1023) {
                // OPL4 clocks FM 192 times per 171 PCM frames at clock / 768.
                constexpr unsigned divider = std::is_same_v<Engine, ymf278b> ? 684 : count == 18 ? 288 : 72;
                s.valid_fields |= VGM_VOICE_FREQUENCY;
                s.frequency_hz = double(clock) * (bf & 1023) * (1u << (bf >> 10)) / (1048576.0 * divider);
            }
        }
        for (unsigned i = 0; i < 4; ++i) {
            if ((carriers & (1u << i)) && envelope_active(fm.debug_operator((slots >> (8 * i)) & 255))) {
                s.active = 1;
                break;
            }
        }
    }
};

// The two slots are local to an instance. OPNA orders Delta-T before rhythm;
// OPNB orders A before B. OPL4 has ROM followed by a separately writable RAM.
struct Bus : ymfm_interface {
    std::vector<uint8_t> image[2];
    int32_t timers[2]{};
    uint32_t busy{};
    void ymfm_set_timer(uint32_t n, int32_t length) override { timers[n] = length; }
    void ymfm_set_busy_end(uint32_t clocks) override { busy = clocks; }
    bool ymfm_is_busy() override { return busy != 0; }
    void advance(uint32_t clocks) {
        busy -= std::min(busy, clocks);
        for (unsigned n = 0; n < 2; n++) {
            if (timers[n] <= 0)
                continue;
            timers[n] -= int32_t(clocks);
            if (timers[n] <= 0) {
                auto over = timers[n];
                m_engine->engine_timer_expired(n);
                if (timers[n] > 0)
                    timers[n] += over;
            }
        }
    }
};
template <class Engine, uint32_t Id, unsigned Divide, unsigned Ports, unsigned VariantId = 0>
struct Yamaha : Bus {
    static constexpr uint32_t channels = Engine::OUTPUTS, divider = Divide;
    static constexpr bool opna = Id == VGM_CHIP_YM2608, opnb = Id == VGM_CHIP_YM2610,
                          opl4 = Id == VGM_CHIP_YMF278B, delta = Id == VGM_CHIP_Y8950;
    static constexpr vgm_chip_support_v1 support{
        Id, VariantId,
        VGM_CAP_TIMING_SAMPLE | VGM_CAP_REG8 | (Ports > 1 ? VGM_CAP_PORT : 0) |
            (channels > 1 && Id != VGM_CHIP_YM2203 ? VGM_CAP_STEREO : 0) |
            (channels > 2 ? VGM_CAP_MULTI_OUTPUT : 0) | ((opna || opnb || opl4 || delta) ? VGM_CAP_ROM : 0) |
            ((opl4 || opna || delta) ? VGM_CAP_RAM : 0)};
    static const vgm_core_descriptor_v1 descriptor;
    static bool flags(uint64_t v) {
        // OPNA already mixes its three SSG voices into one output.
        if constexpr (opna)
            return v <= 3;
        return v == 0 || (Id == VGM_CHIP_YM2203 && v == 1);
    }
    static void roles(uint32_t* role) {
        for (unsigned i = 0; i < channels; ++i) {
            if constexpr (Id == VGM_CHIP_YM2203)
                role[i] = i ? VGM_OUTPUT_SSG : VGM_OUTPUT_FM;
            else if constexpr (channels == 1)
                role[i] = VGM_OUTPUT_MONO;
            else
                role[i] = i == 2 && (opna || opnb) ? VGM_OUTPUT_SSG
                          : i % 2                  ? VGM_OUTPUT_RIGHT
                                                   : VGM_OUTPUT_LEFT;
        }
    }
    static constexpr bool opn = Id == VGM_CHIP_YM2203 || opna || opnb;
    std::optional<std::conditional_t<opn, ObservedOpn<Engine>, Engine>> engine;
    unsigned voice_count() const { return engine->voice_count(); }
    vgm_voice_info_v1 voice_info(unsigned i) const { return engine->voice_info(i); }
    void voice_state(unsigned id, unsigned clock, vgm_voice_state_v1& s) {
        engine->voice_state(id, clock, s);
    }
    void reset() {
        timers[0] = timers[1] = -1;
        busy = 0;
        image[0].clear();
        image[1].clear();
        engine.emplace(*this);
        if constexpr (opn)
            engine->set_fidelity(OPN_FIDELITY_MED);
        engine->reset();
    }
    bool memory(const vgm_memory_v1& m) {
        unsigned slot = m.region_id;
        if (m.region_kind == VGM_REGION_RAM) {
            if (slot || !(support.capabilities & VGM_CAP_RAM))
                return false;
            slot = opl4 ? 1 : 0;
        } else if (m.region_kind != VGM_REGION_ROM || slot > unsigned(opna || opnb))
            return false;
        if ((opna && slot == 1 && m.image_size != 8192) || m.image_size > (opl4 ? 0x400000u : 0x1000000u))
            return false;
        auto& data = image[slot];
        if (data.size() < m.image_size)
            data.resize(size_t(m.image_size));
        if (m.byte_count)
            std::copy_n(m.bytes, size_t(m.byte_count), data.begin() + size_t(m.address));
        return true;
    }
    uint8_t ymfm_external_read(access_class type, uint32_t address) override {
        if (type == ACCESS_IO)
            return 0;
        unsigned slot = (opna && type == ACCESS_ADPCM_A) || (opnb && type == ACCESS_ADPCM_B);
        if (opl4 && address >= image[0].size()) {
            slot = 1;
            address -= uint32_t(image[0].size());
        }
        return address < image[slot].size() ? image[slot][address] : 0;
    }
    void ymfm_external_write(access_class type, uint32_t address, uint8_t value) override {
        if constexpr (opl4) {
            if (type == ACCESS_PCM && address >= image[0].size()) {
                address -= uint32_t(image[0].size());
                if (address < image[1].size())
                    image[1][address] = value;
            }
        } else if constexpr (opna || delta) {
            // ymfm supplies the latched 24-bit address even without a preceding data block.
            if (type == ACCESS_ADPCM_B) {
                if (address >= image[0].size())
                    image[0].resize(size_t(address) + 1);
                image[0][address] = value;
            }
        }
    }
    bool write(const vgm_write_v1& w) {
        if (w.kind != (Ports > 1 ? VGM_WRITE_PORT : VGM_WRITE_REG) || w.port >= Ports)
            return false;
        engine->write(w.port * 2, uint8_t(w.address));
        engine->write(w.port * 2 + 1, uint8_t(w.value));
        if constexpr (opn || Id == VGM_CHIP_YM2151)
            engine->observe_key(w);
        return true;
    }
    static constexpr unsigned peak_voices = opn ? (channels == 4 ? 6 : 9) : Engine::fm_engine::CHANNELS;
    void sample(float* out, float (*peaks)[channels] = nullptr) {
        typename Engine::output_data pcm{};
        if constexpr (Id == VGM_CHIP_YM2151) {
            if (peaks) {
                engine->observe_output(out, peaks);
                advance(divider);
                return;
            }
            engine->generate(&pcm);
        } else if constexpr (opn)
            engine->generate(&pcm);
        else
            engine->generate(&pcm, 1, peaks);
        for (unsigned i = 0; i < channels; ++i)
            out[i] = pcm.data[i] / 32768.f;
        if constexpr (opn)
            if (peaks)
                engine->observe_peaks(out, peaks);
        advance(divider);
    }
};
using Opm = Yamaha<ObservedOpm, VGM_CHIP_YM2151, 64, 1>;
using Opn = Yamaha<ym2203, VGM_CHIP_YM2203, 12, 1>;
using Opna = Yamaha<ym2608, VGM_CHIP_YM2608, 24, 2>;
using Opnb = Yamaha<ym2610, VGM_CHIP_YM2610, 144, 2>;
using OpnbB = Yamaha<ym2610b, VGM_CHIP_YM2610, 144, 2, VGM_VARIANT_YM2610B>;
using Opl2 = Yamaha<ObservedOpl<ym3812>, VGM_CHIP_YM3812, 72, 1>;
using Opl = Yamaha<ObservedOpl<ym3526>, VGM_CHIP_YM3526, 72, 1>;
using Y8950 = Yamaha<ObservedOpl<y8950>, VGM_CHIP_Y8950, 72, 1>;
using Opl3 = Yamaha<ObservedOpl<ymf262>, VGM_CHIP_YMF262, 288, 2>;
using Opl4 = Yamaha<ObservedOpl<ymf278b>, VGM_CHIP_YMF278B, 768, 3>;
constexpr vgm_core_descriptor_v1 describe(const char* id, const char* name, const char* version,
                                          const vgm_chip_support_v1& support) {
    return {sizeof(vgm_core_descriptor_v1),
            1,
            id,
            name,
            version,
            "7c14828549bcfc0fde5347aa32518eb25386d68b",
            "BSD-3-Clause",
            &support};
}
template <> const vgm_core_descriptor_v1 Opm::descriptor = describe("ymfm.opm", "ymfm YM2151", "1.2.1", Opm::support);
template <> const vgm_core_descriptor_v1 Opn::descriptor = describe("ymfm.opn", "ymfm YM2203", "1.2.0", Opn::support);
template <>
const vgm_core_descriptor_v1 Opna::descriptor = describe("ymfm.opna", "ymfm YM2608", "1.2.1", Opna::support);
template <>
const vgm_core_descriptor_v1 Opnb::descriptor = describe("ymfm.opnb", "ymfm YM2610", "1.2.0", Opnb::support);
template <>
const vgm_core_descriptor_v1 OpnbB::descriptor = describe("ymfm.opnb-b", "ymfm YM2610B", "1.2.0", OpnbB::support);
template <>
const vgm_core_descriptor_v1 Opl2::descriptor = describe("ymfm.opl2", "ymfm YM3812", "1.2.0", Opl2::support);
template <> const vgm_core_descriptor_v1 Opl::descriptor = describe("ymfm.opl", "ymfm YM3526", "1.2.0", Opl::support);
template <>
const vgm_core_descriptor_v1 Y8950::descriptor = describe("ymfm.y8950", "ymfm Y8950", "1.2.0", Y8950::support);
template <>
const vgm_core_descriptor_v1 Opl3::descriptor = describe("ymfm.opl3", "ymfm YMF262", "1.2.0", Opl3::support);
template <>
const vgm_core_descriptor_v1 Opl4::descriptor = describe("ymfm.opl4", "ymfm YMF278B", "1.2.0", Opl4::support);
} // namespace
void enable_mdx_opm_retrigger(Core& core) {
    constexpr vgm_host_api_v1 host{sizeof(host), VGM_ABI_MAJOR, VGM_ABI_MINOR, 0};
    if (!core.factory.module && core.factory.api == Native<Opm>::entry(host.abi_major, host.abi_minor, &host))
        Native<Opm>::get(core.instance.get())->chip.engine->mdx_retrigger = true;
}
void enable_s98_opna_retrigger(Core& core) {
    constexpr vgm_host_api_v1 host{sizeof(host), VGM_ABI_MAJOR, VGM_ABI_MINOR, 0};
    if (!core.factory.module && core.factory.api == Native<Opna>::entry(host.abi_major, host.abi_minor, &host))
        Native<Opna>::get(core.instance.get())->chip.engine->s98_retrigger = true;
}
Status add_yamaha(Registry& r) {
    for (auto entry : {Native<Opm>::entry, Native<Opn>::entry, Native<Opna>::entry, Native<Opnb>::entry,
                       Native<OpnbB>::entry, Native<Opl2>::entry, Native<Opl>::entry, Native<Y8950>::entry,
                       Native<Opl3>::entry, Native<Opl4>::entry})
        if (auto error = r.add_builtin(entry))
            return error;
    return {};
}
} // namespace vgm
