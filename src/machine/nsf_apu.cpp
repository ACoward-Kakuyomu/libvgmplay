// SPDX-License-Identifier: MIT
#include "nsf_apu.hpp"
#include "../format/nsf.hpp"

namespace vgm::nsf {
void Dmc::supply(uint8_t data) {
    buffer = data;
    full = true;
    address = address == 0xffff ? 0x8000 : uint16_t(address+1);
    if (--remaining == 0) {
        if (loop) {
            address = start;
            remaining = length;
        } else if (irq_enabled)
            irq = true;
    }
}

void Dmc::tick() {
    if (--timer)
        return;
    timer = period;
    if (!silent) {
        if (shift & 1) {
            if (sample <= 125)
                sample += 2;
        } else if (sample >= 2)
            sample -= 2;
        shift >>= 1;
    }
    if (--bits == 0) {
        bits = 8;
        silent = !full;
        shift = buffer;
        full = false;
    }
}

Apu::Apu(bool is_pal) : pal(is_pal) {
    tables();
    prevL = prevR = -dcValue;
    for (uint16_t address=0x4000; address<=0x4013; ++address)
        write(address,0);
    dmc.timer = dmc.period;
    write(0x4015,0);
    write(0x4015,15);
    write(0x4017,0x40);
}

void Apu::write(uint16_t a, uint8_t v) {
    if (a < 0x4004)
        square1.write(a,v);
    else if (a < 0x4008)
        square2.write(a,v);
    else if (a < 0x400c)
        triangle.write(a,v);
    else if (a < 0x4010)
        noise.write(a,v,pal ? NOISE_PAL : NOISE_NTSC);
    else switch (a) {
    case 0x4010:
        dmc.irq_enabled = (v & 128) != 0;
        if (!dmc.irq_enabled)
            dmc.irq = false;
        dmc.loop = (v & 64) != 0;
        dmc.period = (pal ? DMC_PAL : DMC_NTSC)[v & 15] / 8;
        break;
    case 0x4011: dmc.sample = v & 127; break;
    case 0x4012: dmc.start = uint16_t(0xc000 + v*64); break;
    case 0x4013: dmc.length = uint16_t(1 + v*16); break;
    case 0x4015:
        square1.setEnabled(v & 1);
        square2.setEnabled((v & 2) != 0);
        triangle.setEnabled((v & 4) != 0);
        noise.setEnabled((v & 8) != 0);
        dmc.irq = false;
        if (!(v & 16))
            dmc.remaining = 0;
        else if (!dmc.remaining) {
            dmc.address = dmc.start;
            dmc.remaining = dmc.length;
        }
        break;
    case 0x4017:
        frameIrqEnabled = !(v & 64);
        if (!frameIrqEnabled)
            frameIrqActive = false;
        next_sequence = v >> 7;
        // Writes precede tick(). Count the write cycle as well as the delay.
        delay = odd ? 5 : 4;
        break;
    }
}

uint8_t Apu::status() {
    const auto value = (square1.length ? 1 : 0) | (square2.length ? 2 : 0) |
        (triangle.length ? 4 : 0) | (noise.length ? 8 : 0) | (dmc.remaining ? 16 : 0) |
        (frameIrqActive ? 64 : 0) | (dmc.irq ? 128 : 0);
    frameIrqActive = false;
    return uint8_t(value);
}

// NESdev VRC6 audio. NSF uses the standard register order without mirrors.
bool Vrc6::write(uint16_t address, uint8_t value) {
    if (address == 0x9003) {
        flags = value;
        return true;
    }
    const int reg = address & 0xfff;
    if (address < 0x9000 || address > 0xb002 || reg > 2)
        return false;
    auto& voice = voices[(address >> 12)-9];
    if (reg == 0)
        voice.control = value;
    else if (reg == 1)
        voice.period = (voice.period & 0xf00) | value;
    else {
        voice.period = (voice.period & 255) | ((value & 15) << 8);
        voice.enabled = (value & 128) != 0;
        if (!voice.enabled) {
            voice.step = 0;
            if (address == 0xb002)
                accumulator = 0;
        }
    }
    return true;
}

int Vrc6::tick() {
    const auto bits = shift();
    for (size_t i=0; i<voices.size(); ++i) {
        auto& v = voices[i];
        // Only global halt freezes the divider. Disable holds the sequencer at step zero.
        if (!(flags & 1)) {
            if (v.remaining)
                --v.remaining;
            else {
                v.remaining = v.period >> bits;
                if (v.enabled) {
                    if (i < 2)
                        v.step = (v.step + 1) & 15;
                    else if (++v.step == 14) {
                        v.step = 0;
                        accumulator = 0;
                    } else if (!(v.step & 1))
                        accumulator = uint8_t(accumulator + (v.control & 63));
                }
            }
        }
        if (i < 2)
            output[i] = v.enabled && ((v.control & 128) || 15-v.step <= ((v.control >> 4) & 7))
                            ? v.control & 15 : 0;
    }
    output[2] = accumulator >> 3;
    return output[0]+output[1]+output[2];
}

// NESdev Namco 163 audio. One DAC holds the last voice for 15 CPU cycles.
int N163::tick() {
    if (++cycles < 15)
        return output;
    cycles = 0;
    slot = slot+1 >= count() ? 0 : slot+1;
    auto* v = ram.data() + (0x78 - slot*8);
    const auto [frequency,length,volume] = parameters(slot);
    const int phase = v[1] | (v[3] << 8) | (v[5] << 16);
    const int next = (phase + frequency) % (length << 16);
    const int pos = (v[6] + (next >> 16)) & 255;
    // A waveform can overlap the phase bytes being updated.
    const int wave = (ram[pos / 2] >> (4 * (pos & 1))) & 15;
    output = (wave - 8) * volume;
    v[1] = uint8_t(next);
    v[3] = uint8_t(next >> 8);
    v[5] = uint8_t(next >> 16);
    return output;
}

bool Mmc5::write(uint16_t a, uint8_t value) {
    if (a >= 0x5000 && a <= 0x5007) {
        if ((a & 3) != 1) // no sweep unit
            pulse[(a >> 2) & 1].write(a-0x1000,value);
    } else if (a == 0x5010)
        control = value;
    else if (a == 0x5011) {
        if (!(control & 1))
            input(value);
    } else if (a == 0x5015) {
        pulse[0].setEnabled(value & 1);
        pulse[1].setEnabled(value & 2);
    } else
        return false;
    return true;
}

int Mmc5::tick() {
    if (++divider == 7424) {
        divider = 0;
        for (auto& v : pulse) {
            v.lengthClock();
            v.envClock();
        }
    }
    for (size_t i=0; i<output.size(); ++i) {
        auto& v = pulse[i];
        if (--v.timer <= 0) {
            v.timer = 2*(v.period+1);
            v.counter = (v.counter+1) & 7;
        }
        // Square::sample applies APU sweep and short-period muting.
        output[i] = v.length ? v.volume * DUTY[8*v.duty+v.counter] : 0;
    }
    return output[0]+output[1];
}

void Apu::tick(uint8_t devices) {
    odd = !odd;
    dmc.tick();
    if (devices & 4)
        fds.tick();
    wave_tick();
    if (delay && !--delay) {
        frameCounter = frameStep = 0;
        sequence = next_sequence;
        if (sequence) {
            quarter();
            half();
        }
    } else
        advance();
    accumulate();
    if (devices & 1) {
        vrc6.tick();
        for (size_t i=0; i<vrc6_sum.size(); ++i)
            vrc6_sum[i] += vrc6.output[i];
    }
    if (devices & 0x10) {
        const int value = n163.tick();
        // A count change does not transfer the held DAC to another slot.
        n163_sum[n163.owner()] += value;
    }
    if (devices & 8) {
        mmc5.tick();
        for (size_t i=0; i<pulse_sum.size(); ++i)
            pulse_sum[i] += mmc5.output[i];
        dac_sum += mmc5.dac;
    }
    ready = false;
    phase += 96000u * (pal ? 16u : 12u);
    const uint32_t clock = pal ? 26601712u : 21477272u;
    if (phase >= clock) {
        phase -= clock;
        const int cycles = accCount; // sample() clears the APU counters
        sample();
        if (devices & 4) {
            const double value = fds.sample() * fds_gain;
            expansion[3] = mute & (1u<<8) ? 0.f : float(std::abs(value));
            if (!(mute & (1u<<8)))
                left += value;
        }
        if (devices & 1) {
            // Linear, inverted DAC. Match one full-scale APU pulse.
            int sum = 0;
            for (size_t i=0; i<vrc6_sum.size(); ++i) {
                const int value = mute & (1u<<(5+i)) ? 0 : vrc6_sum[i];
                sum += value;
                expansion[i] = float(double(value)/cycles * squareTable[15*16] / (15*32768.) * vrc6_gain);
            }
            const double mean = double(sum) / cycles;
            const double ac = mean - vrc6_dc;
            vrc6_dc += ac / 1024;
            left -= ac * squareTable[15*16] / (15 * 32768.0) * vrc6_gain;
            vrc6_sum = {};
        }
        if (devices & 8) {
            int sum = 0;
            for (size_t i=0; i<pulse_sum.size(); ++i) {
                const int value = mute & (1u<<(9+i)) ? 0 : pulse_sum[i];
                sum += value;
                expansion[4+i] = float(value * squareTable[15*16] / 15.0 / cycles / 32768.0 * mmc5_gain);
            }
            const double pcm = mute & (1u<<11) ? 0. : dac_sum * tndTable[127*16] / 127.0;
            expansion[6] = float(pcm / cycles / 32768.0 * mmc5_gain);
            const double mean = (sum * squareTable[15*16] / 15.0 + pcm) / cycles;
            const double ac = mean - mmc5_dc;
            mmc5_dc += ac / 1024;
            left -= ac / 32768.0 * mmc5_gain;
            pulse_sum = {};
            dac_sum = 0;
        }
        if (devices & 0x10) {
            // +12 dB relative to a single full-scale APU pulse.
            int sum = 0;
            for (size_t i=0; i<n163_sum.size(); ++i) {
                const int value = mute & (1u<<(12+i)) ? 0 : n163_sum[i];
                sum += value;
                expansion[7+i] = float(double(std::abs(value))/cycles * squareTable[15*16] *
                                       n163_gain / (225*32768.0));
            }
            const double ac = double(sum) / cycles - n163_dc;
            n163_dc += ac / 1024;
            left += ac * squareTable[15*16] * n163_gain / (225 * 32768.0);
            n163_sum = {};
        }
    }
}
}
