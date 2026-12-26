// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ControlSnapshot.h"
#include <cmath>
#include <cstdint>

namespace VectorUI
{
// The WCLAP wire format consists of a Frame followed by count Voice records.
// Only fixed-width scalars cross the boundary. Pitch is in MIDI notes, bend
// in semitones and cutoff in the engine's semitones relative to A4.
struct Expression
{
    float pressure, timbre, bend;
};

struct Voice
{
    std::uint8_t key, channel, scene, gate;
    std::uint32_t id;
    float velocity, pitch;
    Expression expression;
    struct Envelope
    {
        std::int32_t stage;
        float level, phase;
    } amp, filter;
    float lfo[6], cutoff[2], morph[3];
};

struct Scene
{
    float lfo[6], peak, wheel, bend;
    std::int32_t lowest, highest, latest;
};

struct Frame
{
    std::uint32_t count, sustain;
    float rms[2], peak[2];
    Scene scenes[2];
    Expression channels[16];
};

struct LiveState
{
    static constexpr unsigned capacity = 64;
    Frame frame;
    Voice voices[capacity];
};
static_assert(sizeof(Voice) == 96 && sizeof(Frame) == 312);
static_assert(std::is_trivially_copyable_v<LiveState>);

// One fixed-size meter window per editor refresh. Compute true block energy
// before decimation so transients between editor frames remain visible.
class LiveMonitor
{
    double energy[2]{};
    float peak[2]{};
    unsigned samples{};
    double clock{};

  public:
    std::atomic<bool> enabled{false};
    ControlSnapshot<LiveState> snapshots;

    template <int N> bool accumulate(const float *left, const float *right, double rate) noexcept
    {
        if (!enabled.load(std::memory_order_relaxed))
        {
            if (samples)
            {
                samples = 0;
                clock = energy[0] = energy[1] = 0;
                peak[0] = peak[1] = 0;
            }
            return false;
        }
        for (unsigned c = 0; c < 2; ++c)
        {
            const auto *in = c ? right : left;
            for (int i = 0; i < N; ++i)
            {
                energy[c] += double(in[i]) * in[i];
                peak[c] = std::fmax(peak[c], std::fabs(in[i]));
            }
        }
        samples += N;
        clock += 60 * N;
        return clock >= rate;
    }

    void finish(Frame &frame, double rate) noexcept
    {
        for (unsigned c = 0; c < 2; ++c)
        {
            frame.rms[c] = float(std::sqrt(energy[c] / samples));
            frame.peak[c] = peak[c];
            peak[c] = 0;
            energy[c] = 0;
        }
        samples = 0;
        clock -= rate;
    }
};
} // namespace VectorUI
