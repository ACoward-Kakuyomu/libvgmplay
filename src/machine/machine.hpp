// SPDX-License-Identifier: MIT
#pragma once
#include <vgm/scheduler.hpp>
#include <vgm/plugin_api.h>
#include <algorithm>
#include <memory>
#include <map>

namespace vgm {
std::optional<Time> cycle_time(uint64_t cycle, uint32_t hz_num, uint32_t hz_den);

struct BusWrite {
    ChipKey chip;
    Variant variant;
    RegisterWrite reg;
    std::optional<uint64_t> offset;
};
struct BusStep {
    std::optional<uint64_t> delay; // master cycles to next action, absent when idle indefinitely
    std::optional<BusWrite> write;
    // Charge at the current action time. A timer or DMA-only step retires
    // zero instructions. The forwarded write is counted separately.
    uint32_t instructions{1}, internal_io{};
    bool returned{};
};

struct ExecutionConfig {
    uint32_t format{}, song{};
    size_t same_tick{4096};
    bool require_return{};
};

// Borrowed by the synchronous track for the lifetime of its machine.
struct SynchronousVoices {
    virtual std::span<const vgm_voice_info_v1> info() const = 0;
    virtual vgm_voice_state_v1 state(uint32_t id) const = 0;
    virtual void mute(uint32_t id, bool value) = 0;
    virtual void clear(bool enabled) = 0;
    virtual vgm_status pcm_state(uint32_t, vgm_pcm_voice_state_v1&) { return VGM_UNSUPPORTED; }
    virtual vgm_status copy_samples(uint32_t, uint64_t, std::span<int16_t>) { return VGM_UNSUPPORTED; }
    virtual uint32_t peak_path() const { return VGM_PEAK_DIRECT; }
    virtual bool skipped_first() const { return false; }
    virtual float peak(uint32_t id, unsigned bus = 0) const = 0;
protected:
    ~SynchronousVoices() = default;
};

struct ScoreTime {
    uint64_t ms;
    bool faded;
};

class Machine {
public:
    static constexpr uint64_t max_seek_seconds = 600;
    virtual ~Machine() = default;
    virtual SynchronousVoices* monitor() { return nullptr; }
    // Immutable initial image for YM2608 instance 0, valid across restarts.
    virtual std::span<const uint8_t> opna_ram() const { return {}; }
    // Returns the next write before end, or an empty step at end.
    Result<Step> next(uint64_t end, unsigned tenths = 0, bool replay = false);
    Status restart();
    // Only for a fresh score machine constructed without waveform resources.
    std::optional<ScoreTime> measure_score(size_t budget);
    Diagnostic missing_target(ChipKey key, uint64_t tick) const {
        return context({ErrorCode::unsupported, "no core for machine write", {}, key}, tick);
    }
    Status take_warning() {
        auto result = std::move(pending_warning);
        pending_warning.reset();
        return result;
    }
    // Drain complete periods from the synchronous device, including a period
    // ending exactly at the boundary, without executing the next bus action.
    virtual size_t drain(std::span<float>) { return 0; }

protected:
    Machine(uint32_t num, uint32_t den, ExecutionConfig config = {})
        : num_(num), den_(den), config_(config), initializing_(config.require_return),
          // Allow one extra second for render windows and SRC lookahead.
          seek_limit_(den ? std::max<uint64_t>(500000000, ((max_seek_seconds + 1) * num + den - 1) / den)
                          : 0) {}
    // Set by the machine before executing the action, independent of file offset.
    std::optional<uint32_t> pc;
    Status pending_warning;
    bool measuring{}, score_faded{};
    // Perform only the action due now. The machine chooses simultaneous bus priorities.
    virtual Status reset() { return Diagnostic{ErrorCode::unsupported, "machine reset unavailable", {}, {}}; }
    virtual Result<BusStep> dispatch(uint64_t cycle) = 0;

private:
    uint32_t num_, den_;
    ExecutionConfig config_;
    bool initializing_;

protected:
    uint64_t seek_limit_;
    virtual Result<Step> advance(uint64_t end, unsigned tenths, bool replay);
    struct Counters {
        uint64_t tick{}, seek{};
        uint32_t init{}, second{}, io{};

        void begin_tick(uint64_t now) {
            if (tick != now) {
                if (tick / 44100 != now / 44100)
                    second = 0;
                tick = now;
                io = 0;
            }
        }
        const char* charge(uint32_t instructions, uint64_t operations, bool replay, size_t max_io,
                           uint64_t seek_limit) {
            if (instructions > 50000000 - second)
                return "instructions per second limit";
            second += instructions;
            if (replay) {
                if (instructions > seek_limit - seek)
                    return "seek instruction limit";
                seek += instructions;
            }
            if (io + operations > max_io)
                return "sound operations per tick limit";
            io += uint32_t(operations);
            return nullptr;
        }
    } used_;
    // Capture only at a completed next() boundary with warnings already collected.
    struct ExecutionState {
        std::optional<uint32_t> pc;
        Counters used;
        std::optional<uint64_t> due;
        uint64_t order, horizon;
        unsigned stalled, tenths;
        bool initializing;
    };
    ExecutionState execution_state() const {
        return {pc, used_, due_, order_, horizon_, stalled_, horizon_tenths_, initializing_};
    }
    void restore_execution(const ExecutionState& state) noexcept {
        pc = state.pc;
        used_ = state.used;
        due_ = state.due;
        order_ = state.order;
        horizon_ = state.horizon;
        stalled_ = state.stalled;
        horizon_tenths_ = state.tenths;
        initializing_ = state.initializing;
        pending_warning.reset();
    }
    size_t io_limit() const { return std::min<size_t>(4096, config_.same_tick); }
    Diagnostic context(Diagnostic, uint64_t tick) const;

private:
    std::optional<uint64_t> due_{0};
    uint64_t order_{}, horizon_{};
    unsigned stalled_{}, horizon_tenths_{};
};

struct SynchronousTrack {
    ChipKey chip;
    vgm_pcm_format_v1 format;
};

struct ProgramRender {
    std::unique_ptr<Machine> machine;
    std::optional<SynchronousTrack> synchronous;
    uint64_t body_ms{}, fade_ms{};
    std::map<ChipKey, double> file_gains{};
    std::optional<ChipKey> optional_chip{};
    bool mdx_opm_retrigger{};
    bool fmp_opna{};
};
}
