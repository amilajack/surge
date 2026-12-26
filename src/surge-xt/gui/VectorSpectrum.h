// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <juce_dsp/juce_dsp.h>

namespace VectorUI
{
// GUI-side analysis of the existing ScopeAudio stream. Use separate channel
// transforms so a stereo patch with opposite polarity remains visible.
class Spectrum
{
    static constexpr int order = 13, length = 1 << order, bins = length / 2;
    juce::dsp::FFT fft{order};
    juce::dsp::WindowingFunction<float> window{length, juce::dsp::WindowingFunction<float>::hann};
    std::array<std::array<float, length>, 2> samples{};
    std::array<float, 2 * length> work{};
    std::array<float, bins> magnitude{};
    int cursor{}, pending{};
    float rate{};

  public:
    std::array<float, 128> levels{}, peaks{}, positions{};
    float loudest{-1}, levelDb{-100};
    void reset()
    {
        samples = {};
        levels.fill(0);
        peaks.fill(0);
        cursor = pending = 0;
        loudest = -1;
        levelDb = -100;
    }
    bool append(const float *left, const float *right, int count, float sampleRate)
    {
        if (sampleRate <= 0 || count <= 0)
            return false;
        if (rate != sampleRate)
        {
            reset();
            rate = sampleRate;
        }
        for (int i = 0; i < count; ++i)
        {
            samples[0][cursor] = left[i];
            samples[1][cursor] = right[i];
            cursor = (cursor + 1) % length;
        }
        pending += count;
        if (pending < length / 8)
            return false;
        pending = 0;
        magnitude.fill(0);
        for (const auto &channel : samples)
        {
            auto out = std::copy(channel.begin() + cursor, channel.end(), work.begin());
            std::copy(channel.begin(), channel.begin() + cursor, out);
            window.multiplyWithWindowingTable(work.data(), length);
            fft.performFrequencyOnlyForwardTransform(work.data(), true);
            for (int i = 1; i < bins; ++i)
                magnitude[i] = std::max(magnitude[i], work[i] * (2.f / length));
        }

        levels.fill(0);
        loudest = -1;
        levelDb = -100;
        for (int i = 1; i + 1 < bins; ++i)
        {
            float centre = magnitude[i];
            if (centre < .0001f || centre < magnitude[i - 1] || centre <= magnitude[i + 1])
                continue;
            // Interpolate in log magnitude for a sub-bin pitch estimate.
            float a = std::log(std::max(1.e-10f, magnitude[i - 1]));
            float b = std::log(centre);
            float c = std::log(std::max(1.e-10f, magnitude[i + 1]));
            float offset = .5f * (a - c) / std::min(-1.e-8f, a - 2 * b + c);
            float hz = (i + offset) * rate / length;
            float note = 69.f + 12.f * std::log2(hz / 440.f);
            if (!(note >= 0 && note <= 127))
                continue;
            float db = juce::Decibels::gainToDecibels(centre);
            int key = juce::roundToInt(note);
            float level = juce::jlimit(0.f, 1.f, 1.f + db / 80.f);
            if (level > levels[key])
            {
                levels[key] = level;
                positions[key] = note;
            }
            peaks[key] = std::max(peaks[key], levels[key]);
            if (db > levelDb)
            {
                loudest = note;
                levelDb = db;
            }
        }
        return true;
    }
    void paintScope(juce::Graphics &g, int width, int height) const
    {
        for (int ch = 0; ch < 2; ++ch)
        {
            juce::Path trace;
            for (int x = 0; x < width; ++x)
            {
                int index = (cursor + length - 2048 + x * 2048 / width) % length;
                float value = juce::jlimit(-1.f, 1.f, samples[ch][index]);
                float y = height * (.5f - value * .46f);
                if (!x)
                    trace.startNewSubPath(0, y);
                else
                    trace.lineTo(float(x), y);
            }
            g.setColour((ch ? mint : yellow).withAlpha(.8f));
            g.strokePath(trace, juce::PathStrokeType(1.5f));
        }
    }
};
} // namespace VectorUI
