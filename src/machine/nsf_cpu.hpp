// SPDX-License-Identifier: MIT
#pragma once
#include "../format/nsf.hpp"
#include "machine.hpp"
#include <qe6502/qe6502.h>
#ifdef VGM_ENABLE_NSF
#include "nsf_apu.hpp"
#endif

namespace vgm::nsf {
class Cpu {
    const NsfImage& n;
    uint8_t song;
    qe6502_t cpu{};
    qe6502_tick_t bus{};
    NsfImage::Banks banks{};
    std::vector<uint8_t> ram;
    std::array<bool,8> mapped{};
    uint16_t bank_begin() const { return (n.devices & 4) ? 0x5ff6 : 0x5ff8; }
    bool mmc5_ram(uint16_t a) const {
        return (n.devices & 8) && a >= 0x5c00 && a < (n.banked ? bank_begin() : 0x5ff8);
    }
    void load_fds_page(unsigned window, uint8_t page);
    bool init{}, waiting{};
    uint8_t opcode{}, last_data{}, ay_address{}, fm_address{};
    uint64_t started{}, due{};
    uint32_t remainder{};
    void enter(uint16_t);
    void schedule();
    Status execute(uint64_t now);
#ifdef VGM_ENABLE_NSF
    std::optional<uint64_t> halt_at;
    unsigned held{};
    std::array<uint8_t,1016> exram{};
    uint8_t factor[2]{};
    std::optional<uint8_t> bus_read(uint16_t address, bool fetch);
    Status transfer();
#endif
public:
    uint16_t pc{};
    bool overrun{};
    Cpu(const NsfImage& image, uint8_t id) : n(image), song(id), ram(image.image.ram_bytes()) { reset(); }
    void reset();
    bool idle() const { return waiting; }
    uint64_t deadline() const { return due; }
    std::optional<uint8_t> read(uint16_t address, bool fetch = false) const;
    Status cycle(uint64_t now);
    bool fetched{}, sound_io{};
    std::optional<BusWrite> forwarded;
#ifdef VGM_ENABLE_NSF
    Apu apu{n.pal};
#endif
};

class NsfMachine final : public Machine {
    Cpu driver;
#ifdef VGM_ENABLE_NSF
    // One renderer window (256 ticks) plus a sample crossing its boundary.
    std::array<float,(256*96000+44099)/44100+1> pending{};
    struct Monitor final : SynchronousVoices {
        Monitor(Cpu& cpu, const NsfImage& image);
        std::array<vgm_voice_info_v1,20> list{};
        size_t size{};
        Cpu& driver;
        bool is_pal;
        bool enabled{};
        uint64_t cycles{};
        using Frame = std::array<float,20>;
        Frame maximum{};
        std::span<const vgm_voice_info_v1> info() const override;
        vgm_voice_state_v1 state(uint32_t id) const override;
        void mute(uint32_t id, bool value) override;
        void clear(bool on) override { enabled = on; maximum = {}; }
        float peak(uint32_t id, unsigned) const override;
    };
    Monitor voices;
    SynchronousVoices* monitor() override { return &voices; }
    std::array<Monitor::Frame,std::tuple_size_v<decltype(pending)>> inputs{};
    size_t count{};
    size_t drain(std::span<float>) override;
#endif
    Status reset() override {
        driver.reset();
#ifdef VGM_ENABLE_NSF
        count = 0;
        voices.cycles = 0;
        voices.clear(voices.enabled);
#endif
        return {};
    }
    Result<BusStep> dispatch(uint64_t cycle) override;
public:
    NsfMachine(const NsfImage& image, uint8_t song, size_t same_tick)
        : Machine(image.pal ? 26601712u : 21477272u, image.pal ? 16u : 12u,
                  {image.image.format, song, same_tick, true}), driver(image,song)
#ifdef VGM_ENABLE_NSF
        , voices(driver,image)
#endif
    {}
};
}
