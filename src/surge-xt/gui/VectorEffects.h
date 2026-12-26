// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "BiquadFilter.h"
#include "FilterConfiguration.h"

namespace VectorUI
{
// A slot keeps its plot between changes. Delay and modulation plots use a
// fixed time axis so the rate and pre-delay stay visible on a static page.
class EffectPlot
{
    std::vector<float> signature;
    juce::Path paths[4];
    int type{};

  public:
    bool update(SurgeStorage &storage, FxStorage &slot)
    {
        auto &p = slot.p;
        std::vector<float> state{float(slot.type.val.i), float(storage.samplerate),
                                 storage.temposyncratio};
        for (int i = 0; i < n_fx_params; ++i)
        {
            state.push_back(p[i].get_value_f01());
            state.push_back(float(p[i].extend_range));
            state.push_back(float(p[i].temposync));
            state.push_back(float(p[i].deactivated));
        }
        if (signature == state)
            return false;
        signature = std::move(state);
        for (auto &path : paths)
            path.clear();
        type = slot.type.val.i;
        auto trace = [&](int index, auto sample) {
            auto &path = paths[index];
            for (int i = 0; i <= 196; ++i)
            {
                float x = i / 196.f, v = sample(x);
                if (!std::isfinite(v))
                    continue;
                float y = 34.f - 32.f * juce::jlimit(-1.f, 1.f, v);
                if (path.isEmpty())
                    path.startNewSubPath(5.f + i, y);
                else
                    path.lineTo(5.f + i, y);
            }
        };
        auto rate = [&](int i) {
            return std::exp2(p[i].val.f) * (p[i].temposync ? storage.temposyncratio : 1.f);
        };
        switch (type)
        {
        case fxt_chorus4:
            for (int c = 0; c < 4; ++c)
                trace(c, [&](float x) {
                    float phase = juce::MathConstants<float>::twoPi * (2 * x * rate(1) + c * .25f);
                    float ms = 1000 * std::exp2(p[0].val.f) * (1 + p[2].val.f * std::sin(phase));
                    return std::tanh(ms / 35.f) - .6f + (c - 1.5f) * .16f * p[7].get_value_f01();
                });
            break;
        case fxt_distortion:
        {
            auto model = FXWaveShapers[juce::jlimit(0, int(n_fxws) - 1, p[11].val.i)];
            auto op = sst::waveshapers::GetQuadWaveshaper(model);
            sst::waveshapers::QuadWaveshaperState ws{};
            float registers[sst::waveshapers::n_waveshaper_registers]{};
            initializeWaveshaperRegister(model, registers);
            for (int i = 0; i < sst::waveshapers::n_waveshaper_registers; ++i)
                ws.R[i] = SIMD_MM(set1_ps)(registers[i]);
            ws.init = SIMD_MM(cmpeq_ps)(SIMD_MM(setzero_ps)(), SIMD_MM(setzero_ps)());
            float drive = storage.db_to_linear(p[4].get_extended(p[4].val.f));
            trace(0, [&](float x) {
                float sample = 2 * x - 1;
                if (op)
                {
                    auto v = op(&ws, SIMD_MM(set1_ps)(sample * drive), SIMD_MM(set1_ps)(1.f));
                    SIMD_MM(store_ss)(&sample, v);
                }
                return sample;
            });
            break;
        }
        case fxt_reverb:
            for (int band = 0; band < 2; ++band)
                trace(band, [&](float x) {
                    float t = 6 * x - std::exp2(p[0].val.f) /
                                          (p[0].temposync ? storage.temposyncratio : 1.f);
                    if (t < 0)
                        return -.96f;
                    return std::max(-.96f, .96f - 1.92f * t * (1 + band * p[4].val.f) /
                                                      std::exp2(p[3].val.f));
                });
            break;
        case fxt_phaser:
            for (int i = 0; i < juce::jlimit(1, 4, p[8].val.i); ++i)
                trace(i, [&](float x) {
                    return std::tanh(
                        p[0].val.f + (i - 1.5f) * .4f * p[9].val.f +
                        p[4].val.f * std::sin(juce::MathConstants<float>::twoPi * 2 * x * rate(3)));
                });
            break;
        case fxt_eq:
        {
            BiquadFilter a(&storage), b(&storage), c(&storage);
            BiquadFilter *bands[]{&a, &b, &c};
            for (int i = 0; i < 3; ++i)
            {
                auto &band = *bands[i];
                band.coeff_peakEQ(band.calc_omega(p[3 * i + 1].val.f / 12.f), p[3 * i + 2].val.f,
                                  p[3 * i].val.f);
                band.coeff_instantize();
            }
            trace(0, [&](float x) {
                float f = 20 * std::pow(1000.f, x) / storage.samplerate;
                float mag = 1;
                for (int i = 0; i < 3; ++i)
                    if (!p[3 * i].deactivated)
                        mag *= bands[i]->plot_magnitude(f);
                return (juce::Decibels::gainToDecibels(mag) + p[9].val.f) / 24.f;
            });
            break;
        }
        case fxt_conditioner:
            trace(0, [&](float x) {
                return 1 + (std::min(0.f, 60 * x - 48 - p[4].val.f) + p[7].val.f) / 24.f;
            });
            break;
        }
        return true;
    }
    void paint(juce::Graphics &g, int y)
    {
        if (paths[0].isEmpty())
            return;
        juce::Graphics::ScopedSaveState save(g);
        g.setOrigin(463, y + 37);
        g.setColour(black);
        g.fillRect(0, 0, 206, 68);
        g.setColour(rail);
        for (int i = 1; i < 8; ++i)
            g.drawVerticalLine(i * 26, 0, 68);
        g.drawHorizontalLine(34, 0, 206);
        for (int i = 3; i >= 0; --i)
        {
            g.setColour(i ? mint.withAlpha(.85f - .12f * i) : yellow);
            g.strokePath(paths[i], juce::PathStrokeType(1.5f));
        }
    }
};
} // namespace VectorUI
