// SPDX-License-Identifier: MIT
#pragma once
#include <vgm/player.hpp>
#include <optional>
#include <string>
#include <variant>
#include <algorithm>
#include <atomic>
#include <iostream>
#ifdef VGM_BENCH_DEVICE
#include <chrono>
#endif
namespace vgm::cli {
struct Failure { std::string message; };
using Status = std::optional<Failure>;
struct Source {
    Player& player;
    vgm_player_position initial;
    uint64_t frames() const { return initial.total_frames; }
    uint32_t rate() const { return initial.rate; }
    Status seek(uint64_t frame) {
        try {
            player.seek(frame);
            return {};
        } catch (const PlayerError& e) {
            return Failure{e.what()};
        }
    }
    std::variant<size_t, Failure> pull(std::span<float> pcm) {
        try {
            return player.pull(pcm);
        } catch (const PlayerError& e) {
            return Failure{e.what()};
        }
    }
};
// One render worker and one consumer. Reposition only after device_stop has joined callbacks.
class Queue {
    static_assert(std::atomic<uint64_t>::is_always_lock_free);
    static constexpr uint64_t capacity = 8192;
    static constexpr uint64_t block = 512;
    float pcm[capacity * 2]{};
    std::atomic<uint64_t> tail{};
    const uint64_t end;

  public:
#ifdef VGM_BENCH_DEVICE
    // Each counter has a single writer. Report only after device.stop().
    struct Timing {
        using Clock = std::chrono::steady_clock;
        uint64_t count{}, total{}, maximum{};
        void record(Clock::time_point start) {
            const auto elapsed = uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
                Clock::now() - start).count());
            ++count;
            total += elapsed;
            maximum = std::max(maximum, elapsed);
        }
    } worker, callback;
#endif
    explicit Queue(uint64_t length) : end(length) {}
    // Worker only. A timed sleep can last longer than a device period.
    bool needs_refill() const {
        const auto pos = tail.load(std::memory_order_relaxed);
        return pos < end && pos - played.load(std::memory_order_acquire) <= capacity - block;
    }
    uint64_t generation{};
    std::atomic<uint64_t> played{}, underflows{}, drained{};
    // Precondition: stop has joined all callbacks. The epoch check alone cannot protect PCM.
    Status reposition(auto& r, uint64_t frame) {
        if (auto err = r.seek(frame))
            return Failure{err->message};
        ++generation;
        tail = played = frame;
        drained = 0;

        return {};
    }
    Status fill(auto& r) {
        auto pos = tail.load(std::memory_order_relaxed);

        const auto limit =
            std::min(capacity - (pos - played.load(std::memory_order_acquire)), r.frames() - pos);
        uint64_t left = limit;
        while (left) {
            auto at = pos % capacity;
            auto n = std::min({left, capacity - at, block});
#ifdef VGM_BENCH_DEVICE
            auto start = Timing::Clock::now();
#endif
            auto result = r.pull({pcm + 2 * at, size_t(n * 2)});
#ifdef VGM_BENCH_DEVICE
            worker.record(start);
#endif
            if (auto* error = std::get_if<1>(&result))
                return Failure{error->message};
            if (std::get<size_t>(result) != n)
                return Failure{"early playback EOS"};
            pos += n;
            left -= n;
            tail.store(pos, std::memory_order_release);
        }
        return {};
    }
    void read(std::span<float> out, uint64_t epoch) noexcept {
        if (epoch != generation) {
            std::ranges::fill(out, 0.f);
            return;
        }
        auto pos = played.load(std::memory_order_relaxed);
        auto count = std::min<uint64_t>(out.size() / 2, tail.load(std::memory_order_acquire) - pos);
        if (pos == end)
            ++drained;
        while (count) {
            auto at = pos % capacity;
            auto n = std::min(count, capacity - at);
            std::copy_n(pcm + 2 * at, 2 * n, out.data());
            out = out.subspan(2 * n);
            pos += n;
            count -= n;
        }
        played.store(pos, std::memory_order_release);
        if (!out.empty()) {
            std::ranges::fill(out, 0.f);
            if (pos < end)
                ++underflows;
        }
    }
};
// CLI owns the render loop. Device callbacks cannot enter the renderer.
template <class Device> Status run(auto& r, Queue& q, Device& device, bool program = false) {
    bool paused = false;
    while (q.drained.load() < 3) {
        if (!paused) {
            auto err = q.fill(r);
            if (!err)
                err = device.start(q, r.rate());
            if (err) {
                if (auto stopped = device.stop())
                    err->message += "; " + stopped->message;
                return err;
            }
        }
        auto key = device.poll();
        if (key != 'p' && key != 'q' && key != 'r' && key != 'f' && key != 'b')
            continue;
        const auto step = 5ull * r.rate();
        auto target = [&](uint64_t pos) -> uint64_t {
            if (key == 'f')
                return pos + std::min<uint64_t>(step, r.frames() - pos);
            return key == 'b' && pos > step ? pos - step : 0;
        };
        const auto requested = target(q.played.load());
        if (program && requested > 600ull * r.rate()) {
            std::cerr << "program seek exceeds 600 seconds; playback continues\n";
            continue;
        }
        if (auto err = device.stop())
            return Failure{err->message};
        if (key == 'q')
            return q.reposition(r, 0);
        if (key == 'p') {
            paused = !paused;
            continue;
        }
        if (auto err = q.reposition(r, program ? requested : target(q.played.load())))
            return Failure{err->message};
    }
    return device.stop();
}
int play(Player&);
} // namespace vgm::cli
