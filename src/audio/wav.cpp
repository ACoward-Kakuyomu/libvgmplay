// SPDX-License-Identifier: MIT
#include <vgm/render.hpp>
#include <algorithm>
#include <bit>
#include <cmath>
#include <ostream>
namespace vgm {
Status write_wav(std::ostream& out, Renderer& renderer, WavFormat format) {
    if (renderer.frames() == UINT64_MAX)
        return Diagnostic{ErrorCode::invalid_input, "WAV requires finite duration", {}, {}};
    const bool fp = format == WavFormat::f32;
    const uint32_t align = fp ? 8 : 4, overhead = fp ? 50 : 36;
    auto frames = renderer.frames() - renderer.position();
    if (frames > (UINT32_MAX - overhead) / align)
        return Diagnostic{ErrorCode::overflow, "WAV exceeds RIFF limit", {}, {}};
    auto bytes = uint32_t(frames) * align;
    auto le = [&](uint32_t v, unsigned count = 4) {
        for (unsigned i = 0; i < count; i++)
            out.put(char((v >> (8 * i)) & 255));
    };
    out.write("RIFF", 4);
    le(overhead + bytes);
    out.write("WAVEfmt ", 8);
    le(fp ? 18 : 16);
    le(fp ? 3 : 1, 2);
    le(2, 2);
    le(renderer.rate());
    le(renderer.rate() * align);
    le(align, 2);
    le(align * 4, 2);
    if (fp) {
        le(0, 2);
        out.write("fact", 4);
        le(4);
        le(uint32_t(frames));
    }
    out.write("data", 4);
    le(bytes);
    float pcm[2048];
    while (out && renderer.position() < renderer.frames()) {
        auto result = renderer.pull(pcm);
        if (auto* d = std::get_if<Diagnostic>(&result))
            return *d;
        for (float x : std::span(pcm, 2 * std::get<size_t>(result))) {
            if (fp)
                le(std::bit_cast<uint32_t>(x));
            else
                le(uint16_t(std::clamp(std::lround(std::clamp(x, -1.f, 1.f) * 32768), -32768L, 32767L)), 2);
        }
    }
    if (!out)
        return Diagnostic{ErrorCode::core_failure, "WAV write failed", {}, {}};
    return {};
}
} // namespace vgm
