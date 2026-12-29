// SPDX-License-Identifier: MIT
// CLI reference only. The runtime guide does not compile this file or ship miniaudio.h.
#include "playback.hpp"
#include <chrono>
#include <thread>
#include <iostream>
#ifdef _WIN32
#include <conio.h>
#include <io.h>
#else
#include <poll.h>
#include <unistd.h>
#endif
#include <miniaudio.h>
namespace vgm::cli {
namespace {
Failure failure(const char* action, ma_result rc) {
    return {std::string(action) + ": " + ma_result_description(rc)};
}
struct Device {
    ma_device device{};
    bool opened{};
    Queue* queue{};
    uint64_t generation{}, last_frame{};
    ~Device() {
        if (opened)
            ma_device_uninit(&device);
    }
    Status start(Queue& q, uint32_t rate) {
        if (opened) {
            if (!ma_device_is_started(&device))
                return failure("device disconnected", MA_DEVICE_NOT_STARTED);
            return {};
        }
        queue = &q;
        generation = q.generation;
        auto config = ma_device_config_init(ma_device_type_playback);
        config.playback.format = ma_format_f32;
        config.playback.channels = 2;
        config.sampleRate = rate;
        config.periodSizeInFrames = 512;
        config.periods = 2;
        config.pUserData = this;
        config.dataCallback = [](ma_device* d, void* output, const void*, ma_uint32 frames) {
            auto& self = *static_cast<Device*>(d->pUserData);
#ifdef VGM_BENCH_DEVICE
            auto start = Queue::Timing::Clock::now();
#endif
            self.queue->read({static_cast<float*>(output), size_t(frames) * 2}, self.generation);
#ifdef VGM_BENCH_DEVICE
            self.queue->callback.record(start);
#endif
        };
        auto rc = ma_device_init(nullptr, &config, &device);
        if (rc != MA_SUCCESS)
            return failure("device open", rc);
        if (device.playback.format != ma_format_f32 || device.playback.channels != 2 ||
            device.sampleRate != rate) {
            ma_device_uninit(&device);
            return failure("device format", MA_FORMAT_NOT_SUPPORTED);
        }
        std::cerr << "device " << device.playback.internalSampleRate << " Hz, period "
                  << device.playback.internalPeriodSizeInFrames << ", periods "
                  << device.playback.internalPeriods << '\n';
        rc = ma_device_start(&device);
        if (rc != MA_SUCCESS) {
            ma_device_uninit(&device);
            return failure("device start", rc);
        }
        opened = true;
        return {};
    }
    Status stop() {
        if (!opened)
            return {};
        auto rc = ma_device_stop(&device);
        ma_device_uninit(&device);
        last_frame = queue->played.load();
        opened = false;
        if (rc != MA_SUCCESS)
            return failure("device stop", rc);
        return {};
    }
    char poll() {
        if (!opened || !queue->needs_refill())
            std::this_thread::sleep_for(std::chrono::milliseconds(2));
#ifdef _WIN32
        if (_isatty(_fileno(stdin)) && _kbhit()) {
            const int key = _getch();
            if (key != 0 && key != 0xe0)
                return char(key);
            (void)_getch(); // Consume the scan code of an extended key.
        }
#else
        pollfd p{STDIN_FILENO, POLLIN, 0};
        char c;
        if (::poll(&p, 1, 0) > 0 && (p.revents & POLLIN) && ::read(STDIN_FILENO, &c, 1) == 1)
            return c;
#endif
        return 0;
    }
};
} // namespace
int play(Player& player) {
    Source renderer{player, player.position()};
    Queue queue(renderer.frames());
    Device device;
    std::cerr << "p pause/resume, b/f -/+5s, r rewind, q stop (Enter on Unix)\n";
    const auto format = player.format_info().format;
    auto error = run(renderer, queue, device, format != VGM_PLAYER_FORMAT_VGM && format != VGM_PLAYER_FORMAT_S98);
    if (error) {
        std::cerr << error->message << '\n';
        return 5;
    }
#ifdef VGM_BENCH_DEVICE
    for (const auto* timing : {&queue.worker, &queue.callback})
        std::cerr << (timing == &queue.worker ? "worker " : "callback ") << timing->count
                  << " calls, total ns " << timing->total << ", max ns " << timing->maximum << '\n';
#endif
    std::cerr << "played frames " << device.last_frame << ", underruns " << queue.underflows.load() << '\n';
    return 0;
}
} // namespace vgm::cli
