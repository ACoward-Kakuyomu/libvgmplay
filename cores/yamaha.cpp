// SPDX-License-Identifier: MIT
#include "native.hpp"
#include <vgm/registry.hpp>
#include <ymfm_opm.h>
#include <ymfm_opn.h>
#include <ymfm_opl.h>
#include <optional>
namespace vgm {
namespace {
using namespace ymfm;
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
    std::optional<Engine> engine;
    void reset() {
        timers[0] = timers[1] = -1;
        busy = 0;
        image[0].clear();
        image[1].clear();
        engine.emplace(*this);
        if constexpr (Id == VGM_CHIP_YM2203 || opna || opnb)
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
            if (type == ACCESS_ADPCM_B && address < image[0].size())
                image[0][address] = value;
        }
    }
    bool write(const vgm_write_v1& w) {
        if (w.kind != (Ports > 1 ? VGM_WRITE_PORT : VGM_WRITE_REG) || w.port >= Ports)
            return false;
        engine->write(w.port * 2, uint8_t(w.address));
        engine->write(w.port * 2 + 1, uint8_t(w.value));
        return true;
    }
    void sample(float* out) {
        typename Engine::output_data pcm{};
        engine->generate(&pcm);
        for (unsigned i = 0; i < channels; ++i)
            out[i] = pcm.data[i] / 32768.f;
        // Scale only ymfm's SSG buses, before the file's paired volume.
        if constexpr (Id == VGM_CHIP_YM2203) {
            for (unsigned i = 1; i < channels; ++i)
                out[i] *= 0.25f;
        } else if constexpr (opna) {
            out[2] *= 0.5f;
        }
        advance(divider);
    }
};
using Opm = Yamaha<ym2151, VGM_CHIP_YM2151, 64, 1>;
using Opn = Yamaha<ym2203, VGM_CHIP_YM2203, 12, 1>;
using Opna = Yamaha<ym2608, VGM_CHIP_YM2608, 24, 2>;
using Opnb = Yamaha<ym2610, VGM_CHIP_YM2610, 144, 2>;
using OpnbB = Yamaha<ym2610b, VGM_CHIP_YM2610, 144, 2, VGM_VARIANT_YM2610B>;
using Opl2 = Yamaha<ym3812, VGM_CHIP_YM3812, 72, 1>;
using Opl = Yamaha<ym3526, VGM_CHIP_YM3526, 72, 1>;
using Y8950 = Yamaha<y8950, VGM_CHIP_Y8950, 72, 1>;
using Opl3 = Yamaha<ymf262, VGM_CHIP_YMF262, 288, 2>;
using Opl4 = Yamaha<ymf278b, VGM_CHIP_YMF278B, 768, 3>;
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
template <> const vgm_core_descriptor_v1 Opm::descriptor = describe("ymfm.opm", "ymfm YM2151", "1.0.0", Opm::support);
template <> const vgm_core_descriptor_v1 Opn::descriptor = describe("ymfm.opn", "ymfm YM2203", "1.0.1", Opn::support);
template <>
const vgm_core_descriptor_v1 Opna::descriptor = describe("ymfm.opna", "ymfm YM2608", "1.0.1", Opna::support);
template <>
const vgm_core_descriptor_v1 Opnb::descriptor = describe("ymfm.opnb", "ymfm YM2610", "1.0.0", Opnb::support);
template <>
const vgm_core_descriptor_v1 OpnbB::descriptor = describe("ymfm.opnb-b", "ymfm YM2610B", "1.0.0", OpnbB::support);
template <>
const vgm_core_descriptor_v1 Opl2::descriptor = describe("ymfm.opl2", "ymfm YM3812", "1.0.0", Opl2::support);
template <> const vgm_core_descriptor_v1 Opl::descriptor = describe("ymfm.opl", "ymfm YM3526", "1.0.0", Opl::support);
template <>
const vgm_core_descriptor_v1 Y8950::descriptor = describe("ymfm.y8950", "ymfm Y8950", "1.0.0", Y8950::support);
template <>
const vgm_core_descriptor_v1 Opl3::descriptor = describe("ymfm.opl3", "ymfm YMF262", "1.0.0", Opl3::support);
template <>
const vgm_core_descriptor_v1 Opl4::descriptor = describe("ymfm.opl4", "ymfm YMF278B", "1.0.0", Opl4::support);
} // namespace
Status add_yamaha(Registry& r) {
    for (auto entry : {Native<Opm>::entry, Native<Opn>::entry, Native<Opna>::entry, Native<Opnb>::entry,
                       Native<OpnbB>::entry, Native<Opl2>::entry, Native<Opl>::entry, Native<Y8950>::entry,
                       Native<Opl3>::entry, Native<Opl4>::entry})
        if (auto error = r.add_builtin(entry))
            return error;
    return {};
}
} // namespace vgm
