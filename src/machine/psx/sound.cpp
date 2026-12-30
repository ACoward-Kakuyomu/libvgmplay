// SPDX-License-Identifier: BSD-3-Clause
// Copyright (c) pSXAuthor, R. Belmont
// Copyright (c) 2026 kyorohiro (standalone adaptation and C interface)
// Adapted from Tetorica cd57151d84d443e9e507c9ac0c63e47c723baeeb mame-ps1-spu/spu.cpp.
// Terms: third_party/tetorica/cores/mame-ps1-spu/LICENSE
// Single-frame register, envelope and stereo paths with shared PSF RAM, no decoded cache.
#include "machine.hpp"
#include <algorithm>

namespace vgm::psx {
Sound::Sound() {
    rates.generate_linear_rate_table();
    rates.generate_pos_exp_rate_table();
    rates.generate_neg_exp_rate_table();
    rates.generate_decay_rate_table();
    rates.generate_linear_release_rate_table();
    rates.generate_exp_release_rate_table();
    // Advance the standalone noise generator once, as at reset.
    seed = (seed >> 1) | (((seed ^ (seed >> 1) ^ 1) & 1) << 14);
}

void Voice::envelope(spu_device& rates, uint16_t low, uint16_t high) {
    // Tetorica's approximate rates at 44100 Hz, evaluated one sample at a time.
    const int ar = (low >> 8) & 127, sr = (high >> 6) & 127, rr = high & 31;
    const float target = rates.get_sustain_level(low & 15);
    switch (stage) {
    case attack:
        level += (low & 0x8000) ? rates.get_pos_exp_rate(ar) : rates.get_linear_rate(ar);
        if (level >= 1.f)
            stage = target >= 1.f ? sustain : decay;
        break;
    case decay:
        if (level > target)
            level = std::max(target, level - rates.get_decay_rate((low >> 4) & 15));
        if (level <= target)
            stage = sustain;
        break;
    case sustain:
        if (high & 0x8000)
            level += (high & 0x4000) ? rates.get_neg_exp_rate(sr) : rates.get_pos_exp_rate(sr);
        else
            level += (high & 0x4000) ? -rates.get_linear_rate(sr) : rates.get_linear_rate(sr);
        break;
    case release:
        level -= (high & 32) ? rates.get_exp_release_rate(rr) : rates.get_linear_release_rate(rr);
        break;
    }
    level = std::clamp(level, 0.f, 1.f);
}
uint16_t Sound::read(unsigned offset) const {
    if (offset >= 0x200 && offset < 0x260)
        return uint16_t(reg[((offset - 0x200) / 4) * 8 + (offset & 2) / 2] * 2);
    if (offset == 0x1b8 || offset == 0x1ba)
        return uint16_t(reg[0xc0 + (offset & 2) / 2] * 2);
    if (offset >= 0x200)
        throw Diagnostic{ErrorCode::unsupported, "unsupported SPU read", {}, {}};
    return reg[offset / 2];
}
void Sound::write(unsigned offset, uint16_t value) {
    auto reject = [&](const char* why) {
        throw Diagnostic{
            ErrorCode::unsupported, std::string(why) + " at SPU offset " + std::to_string(offset), {}, {}};
    };
    if (offset == 0x19c || offset == 0x19e)
        return; // ENDX is updated by KEY ON and ADPCM loop ends only.
    if (offset >= 0x200 || offset == 0x1ae || offset == 0x1b8 || offset == 0x1ba)
        reject("unsupported SPU write");
    if (offset < 0x184 && (offset & 15) < 4 && (value & 0x8000))
        reject("unsupported SPU volume sweep");
    if (offset < 0x180) {
        auto& v = voices[offset / 16];
        auto slot = offset & 15;
        if (slot == 14)
            v.reader.repeat = value;
        if (slot == 12)
            v.level = int16_t(value) / (value & 0x8000 ? 32768.f : 32767.f);
    }
    if (offset >= 0x188 && offset < 0x190) {
        unsigned base = (offset & 2) ? 16 : 0;
        for (unsigned i = base; i < std::min(base + 16, 24u); ++i) {
            if (!(value & (1u << (i - base))))
                continue;
            auto& v = voices[i];
            if (offset >= 0x18c)
                v.stage = Voice::release;
            else {
                v = {};
                v.stage = Voice::attack;
                v.reader.block = reg[8 * i + 3];
                sources[i].begin(8u * v.reader.block, writes.generation);
                v.reader.repeat = reg[8 * i + 7];
                reg[8 * i + 6] = 1;
                reg[0xce + i / 16] &= uint16_t(~(1u << (i % 16)));
            }
        }
        return;
    }
    if (offset == 0x1a2)
        reverb.set_base(value);
    reg[offset / 2] = value;
}
std::array<float, 2> Sound::sample(Bus& bus, uint32_t muted, Dry* contributions) {
    std::array<int64_t, 2> dry{}, send{};
    int16_t previous = 0;
    std::array<int16_t, 4> captured{};
    for (unsigned i = 0; i < 24; ++i) {
        auto& v = voices[i];
        auto& r = v.reader;
        auto bit = uint16_t(1u << (i % 16));
        auto bank = i / 16;
        bool mod = i && (reg[0xc8 + bank] & bit);
        bool noisy = reg[0xca + bank] & bit;
        auto step = pitch_step(reg[i * 8 + 2], mod, previous);
        auto source = r.sample(bus);
        reg[i * 8 + 7] = r.repeat;
        previous = int16_t(std::clamp((noisy ? noise : source) * v.level, -32768.f, 32767.f));
        if (i == 1 || i == 3)
            captured[i == 1 ? 2 : 3] = previous;
        for (unsigned ch = 0; ch < 2; ++ch) {
            int gain = int16_t(reg[i * 8 + ch] * 2);
            const int contribution = (muted & (1u << i)) ? 0 : int((int64_t(previous) * gain) >> 15);
            if (contributions)
                (*contributions)[i][ch] = contribution;
            dry[ch] += contribution;
            if (reg[0xcc + bank] & bit)
                send[ch] += contribution;
        }
        v.envelope(rates, reg[i * 8 + 4], reg[i * 8 + 5]);
        if (r.advance(bus, step) && !noisy) {
            v.stage = Voice::release;
            v.level = 0;
        }
        if (r.ended)
            reg[0xce + bank] |= bit;
        reg[i * 8 + 6] = uint16_t(v.level * 32767.f);
    }
    if (reg[0xca] || reg[0xcb]) {
        unsigned rate = 65536 / (64 - ((bus.control >> 8) & 63));
        noise_phase += rate * 3 / 2;
        // At maximum rate a sample can cross two steps of the noise generator.
        while (noise_phase > 65535) {
            noise_phase -= 65535;
            seed = (seed >> 1) | (((seed ^ (seed >> 1) ^ 1) & 1) << 14);
            noise = int16_t(seed << 1);
        }
    }
    for (unsigned i = 0; i < 4; ++i)
        bus.store_sound(i * 512 + capture, uint16_t(captured[i]));
    capture = (capture + 1) & 511;
    auto clip = [](int64_t x) { return int16_t(std::clamp<int64_t>(x, -32768, 32767)); };
    auto wet = reverb.process(bus, std::span(reg).last<32>(), {clip(send[0]), clip(send[1])});
    for (unsigned ch = 0; ch < 2; ++ch)
        dry[ch] = clip(dry[ch] + ((int64_t(wet[ch]) * int16_t(reg[0xc2 + ch])) >> 15));
    if ((bus.control & 0xc000) != 0xc000)
        return {};
    return {float(dry[0]) * float(int16_t(reg[0xc0] * 2)) / 1073741824.f,
            float(dry[1]) * float(int16_t(reg[0xc1] * 2)) / 1073741824.f};
}
}
