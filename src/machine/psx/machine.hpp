// SPDX-License-Identifier: MIT
#pragma once
#include "../../format/psf.hpp"
#include "sound.hpp"
#include <optional>
#include "../stereo_voices.hpp"

namespace vgm::psx {
struct Timer {
    uint16_t count{}, mode{0x400}, target{};
    bool hold{}, fired{}, started{};
    bool clock(bool blank, bool edge, bool source, unsigned index);
};
struct Bus {
    explicit Bus(const PsfImage&);
    std::vector<uint8_t> ram;
    std::array<uint8_t, 1024> scratch{};
    std::vector<uint16_t> sound = std::vector<uint16_t>(262144);
    uint32_t cursor{}, irq_address{};
    uint16_t start{}, control{}, transfer_control{4};
    bool spu_irq{};
    uint32_t dev4{0x200931e1};
    bool compatibility{}, common_delay{};
    uint8_t cd_index{};
    uint16_t clear_words{};
    enum Approximation : unsigned { load_compare = 1, cd_init = 2, delay_setting = 4,
                                    spu_clear = 8, empty_append = 16, sim_open = 32,
                                    adsr_byte = 64, startup_load = 128, startup_jump = 256, startup_return = 512 };
    unsigned applied{}, reported{};
    uint32_t stat{}, mask{}, madr{}, bcr{}, chcr{}, dpcr{0x07654321}, dicr{};
    uint32_t word{}, address{}, phase{};
    Sound spu;
    std::array<Timer, 3> timers{};
    // For mapped, aligned words only (instruction fetch or a checked bus read).
    static uint32_t word_at(const uint8_t* p) {
        return p[0] | (uint32_t(p[1]) << 8) | (uint32_t(p[2]) << 16) | (uint32_t(p[3]) << 24);
    }
    uint32_t read(uint32_t address, unsigned width);
    void write(uint32_t address, unsigned width, uint32_t value);
    bool dma_active() const;
    void dma_cycle();
    uint16_t& sound_word(uint32_t index);
    void store_sound(uint32_t index, uint16_t value) {
        sound_word(index) = value;
        spu.writes.mark((index & 0x3ffff) * 2);
    }
    void clock();
    unsigned idle_cycles(unsigned limit);
    uint32_t frame{}, line{}, refresh;
    uint64_t cycles{};
    unsigned io{};

  private:
    uint16_t transfer(bool write, uint16_t value);
    void dma_irq();
};
struct Cpu {
    uint32_t pc{}, next{}, hi{}, lo{}, sr{}, cause{}, epc{}, bad{};
    std::array<uint32_t, 32> r{};
    uint32_t pending{}, value{}, wait{};
    uint32_t compare_pc{}, compare_ins{};
    struct Startup {
        uint32_t loop{}, source{}, destination{}, expected{}, bytes{};
    } startup;
    uint64_t ready{};
    std::optional<uint32_t> interrupt_hook;
    struct Interrupted {
        std::array<uint32_t, 32> registers;
        uint32_t hi, lo, status, epc;
        bool branch_delay;
    };
    std::optional<Interrupted> interrupted;
    uint32_t irq_status{};
    bool hook_irq_supported{};
    bool vblank_auto_ack{}, requires_auto_ack{};
    enum class VolumeStores { unused, left, done } volume_stores{};
    uint32_t volume_caller{};
    bool warned_null_call{};
    unsigned event_count{};
    unsigned timer_slot{16};
    uint32_t timer_handler{};
    bool timer_enabled{}, timer_manual_ack{}, timer_requested{};
    enum class Callback { idle, running, returning } callback{};
    uint32_t enabled_spu_events{}, ready_spu_events{};
    bool slot{}, kernel_entry{};
    struct Heap {
        uint32_t start{}, size{};
        bool mirrored{};
    } heap{};
    bool issue(Bus&, Mode, Status&);
    bool idle_pair(const Bus&) const;

  private:
    void trap(unsigned code);
};
struct Console final : Machine, StereoVoices<24,257> {
    SynchronousVoices* monitor() override { return this; }
    vgm_voice_state_v1 state(uint32_t id) const override;
    vgm_status pcm_state(uint32_t id, vgm_pcm_voice_state_v1& out) override;
    vgm_status copy_samples(uint32_t id, uint64_t offset, std::span<int16_t> dst) override;
    const PsfImage& image;
    Cpu cpu{};
    Bus bus;
    explicit Console(const PsfImage&, size_t same_tick = 4096);
    std::array<float, 514> pending{};
    size_t count{};
    struct Snapshot {
        ExecutionState execution;
        Cpu cpu;
        Bus bus;
    };
    std::unique_ptr<Snapshot> save_for_seek() const;
    // The caller prepares an independent copy before committing a restore.
    void restore_for_seek(Snapshot&& point) noexcept;
    size_t drain(std::span<float>) override;
    Status reset() override;
    Result<BusStep> dispatch(uint64_t cycle) override;

  private:
    uint64_t retired_total{};
    bool cycle(bool sample);
    void report_compatibility();
    Result<Step> advance(uint64_t end, unsigned tenths, bool replay) override;
};
}
