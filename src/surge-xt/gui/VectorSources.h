// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "Oscillator.h"
#include "OscillatorBase.h"
#include "DSPUtils.h"
#include "sst/basic-blocks/dsp/CorrelatedNoise.h"
#include "sst/basic-blocks/dsp/OscillatorDriftUnisonCharacter.h"

namespace VectorUI
{
// Pre-filter source previews. Each oscillator is rendered into its display's
// scratch storage, never by mutating a playing voice or its patch parameters.
class Sources
{
    using Display = Surge::Widgets::OscillatorWaveformDisplay;
    static constexpr int length = 2048;
    using Samples = std::array<float, length>;
    using Signature = std::array<int, 6 + n_osc_params * 3>;
    struct Preview
    {
        Samples raw{};
        std::array<Samples, 5> parts{};
        int voices{}, type{-1};
        Signature signature{};
    };
    Preview preview[3];
    Samples lanes[7]{}, dry[3]{};
    float colour{2};
    std::array<float, 6> gains{};
    int cachedScene{-1};

    static bool render(Display &display, Samples &out, float pitch, int part = -1)
    {
        auto *osc = display.setupOscillator();
        if (!osc)
        {
            out.fill(0);
            return true;
        }
        struct Destroy
        {
            Oscillator *osc;
            ~Destroy() { osc->~Oscillator(); }
        } cleanup{osc};
        if (!osc->allow_display())
        {
            out.fill(0);
            return true;
        }
        if (part >= 0)
            for (int i = 0; i < 3; ++i)
                if (i != part)
                    display.tp[display.oscdata->p[i].param_id_in_scene].f = 0;
        osc->init(pitch, true, true);
        for (int block = 0; block < length; block += BLOCK_SIZE_OS)
        {
            std::unique_lock lock(display.storage->waveTableDataMutex, std::try_to_lock);
            if (!lock)
                return false;
            osc->process_block(pitch);
            std::copy_n(osc->output, BLOCK_SIZE_OS, out.begin() + block);
        }
        return true;
    }
    static bool oscillator(Preview &v, Display &display, float pitch, bool off)
    {
        auto &o = *display.oscdata;
        v.type = o.type.val.i;
        v.voices = 0;
        if (off)
        {
            v.raw.fill(0);
            return true;
        }
        if (v.type == ot_classic && o.p[6].val.i > 1)
        {
            v.voices = std::min(5, o.p[6].val.i);
            sst::basic_blocks::dsp::UnisonSetup<float> spread(v.voices);
            float depth = o.p[5].get_extended(o.p[5].val.f);
            if (o.p[5].absolute)
                depth *= display.storage->note_to_pitch_inv_ignoring_tuning(pitch) * 16 / .9443f;
            v.raw.fill(0);
            for (int i = 0; i < v.voices; ++i)
            {
                if (!render(display, v.parts[i], pitch + depth * spread.detune(i)))
                    return false;
                for (int k = 0; k < length; ++k)
                    v.raw[k] += v.parts[i][k] / std::sqrt(float(v.voices));
            }
            return true;
        }
        if (v.type == ot_modern)
        {
            v.voices = 3;
            for (int i = 0; i < 3; ++i)
                if (!render(display, v.parts[i], pitch, i))
                    return false;
        }
        return render(display, v.raw, pitch);
    }
    static void plot(juce::Graphics &g, const Samples &data, juce::Rectangle<int> bounds,
                     juce::Colour stroke)
    {
        auto r = bounds.toFloat().reduced(2);
        juce::Path path;
        // Show the shape of a source that exceeds full scale instead of a flat top.
        float peak = 1.f;
        for (auto sample : data)
            if (std::isfinite(sample))
                peak = std::max(peak, std::abs(sample));
        for (int i = 0; i < bounds.getWidth(); ++i)
        {
            float x = i / float(bounds.getWidth());
            float sample = data[i * length / bounds.getWidth()];
            float y = r.getCentreY() -
                      r.getHeight() * .46f * (std::isfinite(sample) ? sample / peak : 0.f);
            if (!i)
                path.startNewSubPath(r.getX(), y);
            else
                path.lineTo(r.getX() + x * r.getWidth(), y);
        }
        g.setColour(stroke);
        g.strokePath(path, juce::PathStrokeType(1.2f));
    }

  public:
    void paintUnison(juce::Graphics &g, int index, juce::Rectangle<int> bounds) const
    {
        auto &v = preview[index];
        if (v.type != ot_classic || v.voices <= 1)
            return;
        juce::Graphics::ScopedSaveState clip(g);
        g.reduceClipRegion(bounds);
        for (int i = 0; i < v.voices; ++i)
            plot(g, v.parts[i], bounds, yellow.withAlpha(.24f));
    }
    void invalidate()
    {
        for (auto &v : preview)
            v.signature.fill(0);
    }
    bool update(SurgeStorage &storage, int sc, std::array<Display, 3> &waves)
    {
        auto &s = storage.getPatch().scene[sc];
        bool changed = false;
        if (cachedScene != sc)
        {
            cachedScene = sc;
            invalidate();
        }
        for (int i = 0; i < 3; ++i)
        {
            auto &o = s.osc[i];
            auto &v = preview[i];
            Signature signature{int(storage.samplerate), o.type.val.i, o.octave.val.i,
                                       o.pitch.val.i, o.wt.current_id, s.oscillatorOff[i].val.b};
            int slot = 6;
            for (auto &p : o.p)
            {
                signature[slot++] = p.val.i;
                signature[slot++] = p.deform_type;
                signature[slot++] = p.deactivated | (p.extend_range << 1) | (p.absolute << 2);
            }
            if (v.signature == signature)
                continue;
            auto &w = waves[i];
            w.setStorage(&storage);
            w.setOscStorage(&o);
            float pitch = Display::disp_pitch + 12.f * std::log2(storage.samplerate / 44100.f) +
                          o.pitch.get_extended(o.pitch.val.f) + 12.f * o.octave.val.i;
            if (!oscillator(v, w, pitch, s.oscillatorOff[i].val.b))
                continue;
            v.signature = std::move(signature);
            changed = true;
        }
        bool solo[] = {s.solo_o1.val.b, s.solo_o2.val.b, s.solo_o3.val.b,
                       s.solo_ring_12.val.b, s.solo_ring_23.val.b, s.solo_noise.val.b};
        bool mute[] = {s.mute_o1.val.b, s.mute_o2.val.b, s.mute_o3.val.b,
                       s.mute_ring_12.val.b, s.mute_ring_23.val.b, s.mute_noise.val.b};
        float levels[] = {s.level_o1.val.f, s.level_o2.val.f, s.level_o3.val.f,
                          s.level_ring_12.val.f, s.level_ring_23.val.f, s.level_noise.val.f};
        bool anySolo = std::find(std::begin(solo), std::end(solo), true) != std::end(solo);
        for (int i = 0; i < 6; ++i)
        {
            float gain = (anySolo ? solo[i] : !mute[i]) ? amp_to_linear(levels[i]) : 0;
            changed |= gains[i] != gain;
            gains[i] = gain;
        }
        if (!changed && colour == s.noise_colour.val.f)
            return false;
        colour = s.noise_colour.val.f;
        float prev{}, prev2{}, noise{};
        juce::Random random(1937);
        for (int k = 0; k < length; ++k)
        {
            for (int i = 0; i < 3; ++i)
                lanes[i][k] = preview[i].raw[k] * gains[i];
            for (int i = 0; i < 2; ++i)
            {
                dry[i][k] = preview[i].raw[k] * preview[i + 1].raw[k];
                lanes[3 + i][k] = dry[i][k] * gains[3 + i];
            }
            if (!(k & 1))
                noise = sst::basic_blocks::dsp::correlated_noise_o2mk2_supplied_value(
                    prev, prev2, colour, random.nextFloat() * 2 - 1);
            dry[2][k] = noise;
            lanes[5][k] = noise * gains[5];
            lanes[6][k] = 0;
            for (int i = 0; i < 6; ++i)
                lanes[6][k] += lanes[i][k];
        }
        return true;
    }
    void paint(juce::Graphics &g, bool mix, bool playing) const
    {
        if (!mix)
        {
            plot(g, dry[0], {1,94,92,48}, gains[3] ? yellow : muted);
            plot(g, dry[1], {1,280,92,50}, gains[4] ? yellow : muted);
            plot(g, dry[2], {1006,94,90,59}, gains[5] ? mint : muted);
            return;
        }
        for (int i = 0; i < 6; ++i)
        {
            juce::Rectangle<int> r{i * 240 + 6, 75, 228, 103};
            g.setColour(black);
            g.fillRect(r);
            if (i < 3 && preview[i].voices)
            {
                auto &v = preview[i];
                auto parts = r.removeFromTop(60);
                for (int j = 0; j < v.voices; ++j)
                    plot(g, v.parts[j], parts.removeFromTop(60 / v.voices), mint);
            }
            if (!gains[i])
                plot(g, i < 3 ? preview[i].raw : dry[i - 3], r, muted.withAlpha(.4f));
            else
                plot(g, lanes[i], r, yellow);
        }
        text(g, {736, 705, 680, 19}, playing ? "Stereo output" : "Source sum   /   before filters",
             muted, juce::Justification::centredLeft);
        g.setColour(black);
        g.fillRect(736, 725, 680, 66);
        plot(g, lanes[6], {736, 725, 680, 66}, mint);
    }
};
} // namespace VectorUI
