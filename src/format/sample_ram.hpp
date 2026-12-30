// SPDX-License-Identifier: MIT
#pragma once
#include <array>
#include <cstdint>

namespace vgm {
template<unsigned Bytes>
struct SampleRamWrites {
    std::array<uint64_t, Bytes / 256> pages{};
    uint64_t generation{};
    void mark(unsigned addr) { pages[addr / 256] = ++generation; }
};

// Coordinates in encoded RAM are private. A public copy starts at decoded sample 0.
struct SampleRange {
    uint64_t trigger{}, material{}, generation{};
    unsigned address{}, length{};
    bool examined{};

    void begin(unsigned addr, uint64_t current) {
        ++trigger;
        capture(addr,current);
    }
    void capture(unsigned addr, uint64_t current) {
        generation = current;
        address = addr;
        length = 0;
        examined = false;
    }

    template<unsigned Block, unsigned Samples, unsigned Bytes, class Flags>
    unsigned inspect(const SampleRamWrites<Bytes>& writes, Flags flags) {
        if (!examined) {
            examined = true;
            for (unsigned pos = address; pos <= Bytes - Block; pos += Block) {
                const auto bits = flags(pos);
                if (bits & 1) {
                    if (!(bits & 2))
                        length = (pos + Block - address) / Block * Samples;
                    break;
                }
            }
        }
        if (length) {
            const unsigned last = address + length / Samples * Block - 1;
            for (unsigned i = address / 256; i <= last / 256; ++i)
                if (writes.pages[i] > generation) {
                    ++material;
                    length = 0;
                    break;
                }
        }
        return length;
    }
};
}
