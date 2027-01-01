// SPDX-License-Identifier: MIT
#include "machine.hpp"
#include <algorithm>

namespace vgm {
std::optional<Time> cycle_time(uint64_t cycle, uint32_t hz_num, uint32_t hz_den) {
    if (!hz_den)
        return {};
    // Split at whole seconds to keep the products portable even for large denominators.
    uint32_t rem = 0;
    auto seconds = advance_ratio(cycle, hz_den, hz_num, rem);
    if (!seconds || *seconds > UINT64_MAX / 44100)
        return {};
    const auto tail = uint64_t(rem) * 44100;
    return add_time({*seconds * 44100}, {tail / hz_num, uint32_t(((tail % hz_num) << 32) / hz_num)});
}

std::optional<ScoreTime> Machine::measure_score(size_t budget) {
    measuring = true;
    uint64_t cycle = 0;
    unsigned stalled = 0;
    while (budget--) {
        auto result = dispatch(cycle);
        auto* step = std::get_if<BusStep>(&result);
        if (!step) return {};
        if (step->write) {
            auto time = cycle_time(cycle,num_,den_);
            if (!time) return {};
            used_.begin_tick(time->tick);
            if (used_.charge(0,1,false,io_limit(),0)) return {};
        }
        if (!step->delay)
            return ScoreTime{(cycle * 1000 + num_ - 1) / num_, score_faded};
        if (*step->delay > (UINT64_MAX - num_) / 1000 - cycle) return {};
        if (*step->delay) stalled = 0;
        else if (++stalled > 1024) return {};
        cycle += *step->delay;
    }
    return {};
}

Status Machine::restart() {
    pc.reset();
    pending_warning.reset();
    initializing_ = config_.require_return;
    used_ = {};
    due_ = 0;
    order_ = horizon_ = 0;
    stalled_ = horizon_tenths_ = 0;
    return reset();
}

Diagnostic Machine::context(Diagnostic error, uint64_t tick) const {
    error.message += " (format=" + std::to_string(config_.format) + ", song=" +
                     std::to_string(config_.song) + ", tick=" + std::to_string(tick);
    if (pc)
        error.message += ", PC=" + std::to_string(*pc);
    error.message += ")";
    return error;
}

Result<Step> Machine::next(uint64_t end, unsigned tenths, bool replay) {
    if (tenths > 9 || end < horizon_ || (end == horizon_ && tenths < horizon_tenths_))
        return Diagnostic{ErrorCode::invalid_input, "decreasing machine horizon", {}, {}};
    horizon_ = end;
    horizon_tenths_ = tenths;
    return advance(end, tenths, replay);
}

Result<Step> Machine::advance(uint64_t end, unsigned tenths, bool replay) {
    auto timeout = [&] {
        return context({ErrorCode::overflow, "INIT time limit", {}, {}}, 44100);
    };
    while (due_) {
        auto time = cycle_time(*due_, num_, den_);
        if (!time)
            return Diagnostic{ErrorCode::overflow, "invalid machine clock or time overflow", {}, {}};
        if (time->tick > end)
            break;
        if (time->tick == end) {
            // Compare the exact remainder, not the truncated Q32 event time.
            auto rem = ((*due_ % num_) * den_ % num_) * 44100 % num_;
            if (rem * 10 >= uint64_t(tenths) * num_)
                break;
        }
        if (initializing_ && time->tick >= 44100)
            return timeout();
        auto result = dispatch(*due_);
        if (auto* error = std::get_if<Diagnostic>(&result))
            return context(std::move(*error), time->tick);
        auto& step = std::get<BusStep>(result);
        auto limit = [&](const char* reason) {
            Diagnostic d{ErrorCode::overflow, reason, {}, {}};
            if (step.write && step.write->offset)
                d.source = FilePosition{*step.write->offset, time->tick, order_};
            return context(std::move(d), time->tick);
        };
        used_.begin_tick(time->tick);
        if (initializing_) {
            if (step.instructions > 5000000 - used_.init)
                return limit("INIT instruction limit");
            used_.init += step.instructions;
            initializing_ = !step.returned;
        }
        const uint64_t io = uint64_t(step.internal_io) + step.write.has_value();
        if (auto reason = used_.charge(step.instructions, io, replay, io_limit(), seek_limit_))
            return limit(reason);
        if (step.delay) {
            if (*step.delay > UINT64_MAX - *due_)
                return limit("machine cycle overflow");
            if (!*step.delay && ++stalled_ > 1024)
                return limit("machine made no progress");
            if (*step.delay)
                stalled_ = 0;
            *due_ += *step.delay;
        } else {
            due_.reset();
        }
        if (step.write) {
            if (order_ == UINT64_MAX)
                return limit("machine write order overflow");
            auto& w = *step.write;
            FilePosition pos{w.offset.value_or(UINT64_MAX), time->tick, order_++};
            return Step{*time, TypedOperation{*time, pos, w.chip, w.variant, w.reg}};
        }
    }
    if (initializing_ && end >= 44100)
        return timeout();
    return Step{{end, uint32_t((uint64_t(tenths) << 32) / 10)}, {}};
}
}
