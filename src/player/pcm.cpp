// SPDX-License-Identifier: MIT
#include <vgm/player.h>
#include <picosha2.h>
#include <algorithm>
#include <array>
#include <new>
#include <span>

bool identifiable_pcm_format(uint32_t format) noexcept {
    switch (format) {
    case VGM_PCM_SIGNED_8:
    case VGM_PCM_C140_COMPRESSED:
    case VGM_PCM_ASIC219_MULAW:
    case VGM_PCM_MULTIPCM_12:
    case VGM_PLAYER_PCM_SPC_BRR:
    case VGM_PLAYER_PCM_PSX_ADPCM:
        return true;
    default:
        return false;
    }
}

vgm_status VGM_CALL identify_copy(uint32_t format, const int16_t* samples, uint64_t count,
                                  vgm_player_sample_key* out) noexcept {
    if (!out || out->struct_size < sizeof(*out) || !samples || !count ||
        !identifiable_pcm_format(format))
        return VGM_INVALID_ARGUMENT;
    if (count > PTRDIFF_MAX / sizeof(int16_t))
        return VGM_OVERFLOW;
    try {
        auto input = std::span(samples, static_cast<size_t>(count));
        picosha2::hash256_one_by_one hash;
        // Bound PicoSHA2's temporary vector and make the byte order explicit.
        std::array<uint8_t, 1024> bytes;
        while (!input.empty()) {
            const auto n = std::min(input.size(), bytes.size() / 2);
            for (size_t i = 0; i < n; ++i) {
                auto bits = static_cast<uint16_t>(input[i]);
                bytes[2 * i] = static_cast<uint8_t>(bits);
                bytes[2 * i + 1] = static_cast<uint8_t>(bits >> 8);
            }
            hash.process(bytes.data(), bytes.data() + 2 * n);
            input = input.subspan(n);
        }
        hash.finish();
        *out = {sizeof(*out), 1, format, 1, count, {}};
        hash.get_hash_bytes(std::begin(out->sha256), std::end(out->sha256));
        return VGM_OK;
    } catch (const std::bad_alloc&) {
        return VGM_OUT_OF_MEMORY;
    } catch (...) {
        return VGM_CORE_ERROR;
    }
}
