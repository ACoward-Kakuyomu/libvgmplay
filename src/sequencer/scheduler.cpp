// SPDX-License-Identifier: MIT
#include <vgm/scheduler.hpp>
namespace vgm {
Result<Step> Scheduler::next(Time horizon) {
    if (horizon < now_)
        return Diagnostic{ErrorCode::invalid_input, "decreasing horizon", {}, {}};
    if (done())
        return Step{now_, {}, true};
    if (pending_) {
        Step step{now_, pending_, false, true};
        pending_.reset();
        return step;
    }
    // Strict comparison leaves ties to file commands, then to the lowest stream ID.
    Dac* first = nullptr;
    Time deadline = due_;
    for (auto& [id, stream] : streams_)
        if (stream.remaining && stream.due < deadline) {
            first = &stream;
            deadline = stream.due;
        }
    if (horizon < deadline) {
        now_ = horizon;
        return Step{now_, {}};
    }
    if (first)
        return emit(*first);
    const auto& cmd = song_.commands[index_];
    if (same_ >= song_.same_tick_limit)
        return Diagnostic{ErrorCode::overflow, "same-tick execution limit", cmd.source, {}};
    uint64_t wait = cmd.wait;
    if (song_.s98 && cmd.wait) {
        auto delta = song_.s98->advance(cmd.wait, sync_phase_);
        if (!delta)
            return Diagnostic{ErrorCode::overflow, "S98 wait overflow", cmd.source, {}};
        wait = *delta;
    }
    auto after = add_time(due_, Time{wait});
    if (!after)
        return Diagnostic{ErrorCode::overflow, "playback tick overflow", cmd.source, {}};
    const auto previous = now_;
    now_ = due_;
    auto reject = [&](Diagnostic error) {
        now_ = previous;
        return error;
    };
    Step step{now_, {}};
    if (auto* w = std::get_if<Write>(&cmd.payload))
        step.write = TypedOperation{now_, cmd.source, w->chip, w->variant, w->reg};
    if (auto* b = std::get_if<Block>(&cmd.payload))
        if (auto error = block(cmd, *b, step))
            return reject(std::move(*error));
    if (auto* t = std::get_if<Transfer>(&cmd.payload)) {
        auto source = std::span(banks_[t->type & 127].bytes);
        constexpr uint64_t size = 1u << 24;
        if (t->from > source.size() || t->length > source.size() - t->from || t->length > size - t->to)
            return reject(Diagnostic{ErrorCode::invalid_input, "PCM RAM transfer out of range", cmd.source, t->chip,
                              cmd.opcode});
        MemoryWrite write{MemoryRegion::ram, 0, size, t->to,
                          std::as_bytes(source.subspan(t->from, t->length))};
        step.write = TypedOperation{now_, cmd.source, *t->chip, t->variant, write};
    }
    if (auto* s = std::get_if<Stream>(&cmd.payload)) {
        const auto& data = banks_[0].bytes;
        if (cmd.opcode >= 0x90 && cmd.opcode <= 0x95) {
            if (auto error = control(cmd, *s))
                return reject(std::move(*error));
        } else if (cmd.opcode == 0xe0) {
            if (s->start > data.size())
                return reject(Diagnostic{ErrorCode::invalid_input, "DAC seek outside bank", cmd.source, s->chip,
                                  cmd.opcode});
            dac_offset_ = s->start;
        } else {
            if (dac_offset_ >= data.size())
                return reject(Diagnostic{ErrorCode::invalid_input, "DAC read outside bank", cmd.source, s->chip,
                                  cmd.opcode});
            step.stream = true;
            step.write = TypedOperation{now_, cmd.source, *s->chip, s->variant,
                                        RegisterWrite{s->kind, 0, s->reg, data[dac_offset_++], 8}};
        }
    }
    same_ = wait ? 0 : same_ + 1;
    due_ = *after;
    ++index_;
    if (done() && song_.loop && (!remaining_ || *remaining_)) {
        repeated_ = true;
        loop_offset_ = due_.tick - song_.commands[*song_.loop].source.tick;
        index_ = *song_.loop;
        if (remaining_)
            --*remaining_;
    }
    step.eos = done();
    return step;
}
} // namespace vgm
