// SPDX-License-Identifier: MIT
#include <vgm/scheduler.hpp>

namespace vgm {
Status Scheduler::control(const Command& cmd, const Stream& s) {
    auto invalid = [&](const char* message) {
        return Diagnostic{ErrorCode::invalid_input, message, cmd.source, s.chip, cmd.opcode};
    };
    if (cmd.opcode == 0x94) {
        for (auto& [id, d] : streams_)
            if (s.id == 255 || s.id == id)
                d.remaining = 0;
        return {};
    }
    auto& d = streams_[s.id];
    if (cmd.opcode == 0x90) {
        d = {};
        d.target = &s;
        return {};
    }
    if (!d.target)
        return invalid("stream not configured");
    if (cmd.opcode == 0x91) {
        if (s.bank >= banks_.size() || (s.bank == 8 && song_.metadata.version < 0x172) || !s.step)
            return invalid("invalid stream bank or step");
        d.bank = s.bank;
        d.base = s.base;
        d.step = s.step;
        return {};
    }
    if (cmd.opcode == 0x92) {
        if (!s.frequency || s.frequency > 1000000)
            return invalid("invalid stream frequency");
        if (d.remaining) {
            // At an integer file tick the outstanding part of a period is an
            // integer in 1/44100 units, including when the deadline is now.
            auto left = (d.due.tick - now_.tick) * d.frequency + d.phase;
            auto next = add_time(now_, Time{left / s.frequency});
            if (!next)
                return Diagnostic{ErrorCode::overflow, "stream deadline overflow", cmd.source, s.chip, cmd.opcode};
            d.phase = uint32_t(left % s.frequency);
            d.due = {next->tick, uint32_t((uint64_t(d.phase) << 32) / s.frequency)};
        }
        d.frequency = s.frequency;
        return {};
    }
    if (!d.frequency || !d.step)
        return invalid("stream needs bank and frequency");
    auto& bank = banks_[d.bank];
    size_t end = bank.bytes.size();
    bool fast = cmd.opcode == 0x95;
    unsigned mode = fast ? 3 : (s.mode & 15);
    size_t start = d.offset;
    if (fast) {
        if ((s.mode & ~0x11) || s.block >= bank.blocks.size())
            return invalid("invalid stream block or flags");
        auto range = bank.blocks[s.block];
        start = range.offset;
        end = start + range.length;
    } else {
        if ((s.mode & ~0x93) || mode > 3)
            return invalid("invalid stream mode");
        if (s.start != UINT32_MAX)
            start = s.start;
    }
    if (!mode && s.start == UINT32_MAX)
        return {};
    const auto bytes = (d.target->width_bits + 7u) / 8;
    auto base = d.base * bytes;
    auto stride = d.step * bytes;
    if (start > end || base > end - start)
        return invalid("stream start outside bank");
    auto span = end - start - base;
    size_t available = span < bytes ? 0 : 1 + (span - bytes) / stride;
    if (!mode) {
        if (d.remaining > available)
            return invalid("stream reposition outside bank");
        // Only the current pass changes. Keep direction, deadline and the original loop.
        d.offset = start;
        d.count = d.remaining;
        return {};
    }
    uint64_t count = mode == 1   ? s.length
                     : mode == 2 ? (uint64_t(s.length) * d.frequency + 999) / 1000
                                 : available;
    if (!count || count > available)
        return invalid("invalid stream length");
    d.loop_offset = d.offset = start;
    d.loop_count = d.count = d.remaining = size_t(count);
    d.reverse = (s.mode & 16) != 0;
    d.loop = (s.mode & (fast ? 1 : 128)) != 0;
    d.start = &cmd;
    d.due = now_;
    d.phase = 0;
    return {};
}

Result<Step> Scheduler::emit(Dac& d) {
    auto& target = *d.target;
    auto chip = *target.chip;
    auto& cmd = *d.start;
    const auto time = d.due;
    std::optional<TypedOperation> second;
    auto bytes = (target.width_bits + 7u) / 8;
    auto index = d.reverse ? d.remaining - 1 : d.count - d.remaining;
    auto offset = uint64_t(d.offset) + (uint64_t(index) * d.step + d.base) * bytes;
    auto& data = banks_[d.bank].bytes;
    if (offset + bytes > data.size())
        return Diagnostic{ErrorCode::invalid_input, "stream read outside bank", cmd.source, chip, cmd.opcode};
    auto value = uint32_t(data[size_t(offset)]);
    if (bytes == 2)
        value |= uint32_t(data[size_t(offset) + 1]) << 8;
    RegisterWrite w{target.kind, target.port, target.reg, value, target.width_bits};
    using enum ChipId;
    switch (chip.id) {
    case pwm:
        w.value &= 4095;
        break;
    case rf5c68:
    case rf5c164:
    case huc6280:
        w.port = 0;
        w.address = target.reg & 15;
        if (target.port != 255) {
            second = TypedOperation{time, cmd.source, chip, target.variant, w};
            w.address = target.reg >> 4;
            w.value = target.port;
        }
        break;
    default:
        break;
    }
    const unsigned cost = second ? 2 : 1;
    if (cost > song_.stream_write_limit - writes_)
        return Diagnostic{ErrorCode::overflow, "stream write limit", cmd.source, chip, cmd.opcode};
    const bool restart = d.remaining == 1 && d.loop;
    const size_t remaining = restart ? d.loop_count : d.remaining - 1;
    if (remaining) {
        auto period = d.phase + 44100;
        auto next = add_time(Time{time.tick}, Time{period / d.frequency});
        if (!next)
            return Diagnostic{ErrorCode::overflow, "stream deadline overflow", cmd.source, chip, cmd.opcode};
        d.phase = period % d.frequency;
        d.due = {next->tick, uint32_t((uint64_t(d.phase) << 32) / d.frequency)};
    }
    now_ = time;
    writes_ += cost;
    pending_ = second;
    if (restart) {
        d.offset = d.loop_offset;
        d.count = d.loop_count;
    }
    d.remaining = remaining;
    return Step{now_, TypedOperation{now_, cmd.source, chip, target.variant, w}, false, true};
}
} // namespace vgm
