// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "UserDefaults.h"
namespace VectorUI
{
// Sample a bounded overview under the table lock. All projection, spectral
// analysis and drawing happen after releasing the audio engine's lock.
class Table final : public juce::Component
{
    static constexpr int rows = 24, steps = 128;
    using Samples = std::array<float, steps>;
    std::array<Samples, rows> samples{};
    std::array<std::array<float, 32>, rows> spectrum{};
    unsigned revision{};
    int count{}, total{}, mode{1}, active{};
    float morph{}, low{}, high{}, playing{-1};
    SurgeStorage *storage{};
    Surge::Widgets::OscillatorWaveformDisplay *display{};
    Button select;
    static constexpr const char *names[] = {"Box",        "Stack",          "Ridgeline",
                                            "Polar",      "Filmstrip",      "Harmonic map",
                                            "Morph band", "Table vs output"};
    void choose(int id)
    {
        mode = id;
        select.setButtonText(names[id]);
        // "Table vs output" keeps the oscillator's output below the table.
        if (display)
        {
            display->covered = id == 7 ? 82 : 0;
            display->repaint();
        }
        repaint();
    }
    void analyse()
    {
        for (int j = 0; j < count; ++j)
            for (int harmonic = 1; harmonic <= 32; ++harmonic)
            {
                float re = 0, im = 0;
                for (int k = 0; k < steps; ++k)
                {
                    const float a = juce::MathConstants<float>::twoPi * harmonic * k / steps;
                    re += samples[j][k] * std::cos(a);
                    im += samples[j][k] * std::sin(a);
                }
                spectrum[j][harmonic - 1] = std::min(1.f, 2 * std::sqrt(re * re + im * im) / steps);
            }
    }

  public:
    unsigned version() const { return revision; }
    int view() const { return isVisible() ? mode : 0; }
    int frames() const { return count; }
    int frameCount() const { return total; }
    float position() const { return morph; }
    // The motion layer draws the moving trace. Only its frame number is text.
    void follow(float position)
    {
        if (!std::isfinite(position))
            position = -1;
        const int before = frameNumber();
        playing = std::min(position, 1.f);
        if (before != frameNumber())
            repaint(0, 0, 166, 21);
    }
    int frameNumber() const
    {
        return 1 + juce::roundToInt((playing < 0 ? morph : playing) * std::max(0, total - 1));
    }
    const float *overview() const { return samples.front().data(); }
    static constexpr int resolution() { return steps; }
    Table()
    {
        setInterceptsMouseClicks(false, true);
        select.setTitle("Wavetable view");
        recolour();
        select.setBounds(175, 0, 124, 22);
        addAndMakeVisible(select);
        select.onClick = [this] {
            juce::PopupMenu m;
            for (int i = 0; i < 8; ++i)
                m.addItem(i + 1, names[i], true, i == mode);
            m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(&select),
                            [self = juce::Component::SafePointer<Table>(this)](int id) {
                                if (!self || !id)
                                    return;
                                self->choose(id - 1);
                                Surge::Storage::updateUserDefaultValue(
                                    self->storage, Surge::Storage::VectorTableView, id - 1);
                                self->count = 0;
                            });
        };
    }
    void attach(Surge::Widgets::OscillatorWaveformDisplay &w)
    {
        display = &w;
        storage = w.storage;
        choose(juce::jlimit(
            0, 7,
            Surge::Storage::getUserDefaultValue(storage, Surge::Storage::VectorTableView, 1)));
        count = 0;
        setVisible(w.oscdata->type.val.i == ot_wavetable);
    }
    void update(const LiveState &state, int sc, int index, const Reach &reach)
    {
        if (!isVisible() || !mode || !display || display->oscdata->type.val.i != ot_wavetable)
            return;
        auto &o = *display->oscdata;
        float pos = juce::jlimit(0.f, 1.f, o.p[0].val.f);
        float lo = std::max(0.f, pos + reach.low), hi = std::min(1.f, pos + reach.high);
        const Voice *latest = nullptr;
        for (unsigned i = 0; i < state.frame.count; ++i)
        {
            auto &voice = state.voices[i];
            if (voice.scene != sc)
                continue;
            if (!latest || latest->id < voice.id)
                latest = &voice;
            float current = juce::jlimit(0.f, 1.f, voice.morph[index]);
            lo = std::min(lo, current);
            hi = std::max(hi, current);
        }
        if (latest && std::isfinite(latest->morph[index]))
            pos = juce::jlimit(0.f, 1.f, latest->morph[index]);
        bool changed = false;
        {
            std::unique_lock<std::mutex> guard(storage->waveTableDataMutex, std::try_to_lock);
            if (!guard.owns_lock())
                return;
            auto &wt = o.wt;
            int n = wt.everBuilt ? wt.SourceFrameCount() : 0;
            if (n <= 0 || wt.size <= 0)
            {
                if (count)
                {
                    ++revision;
                    count = 0;
                    repaint();
                }
                return;
            }
            changed = total != n || !count;
            total = n;
            count = std::min(n, rows);
            for (int j = 0; j < count; ++j)
            {
                auto *data = wt.TableF32WeakPointers[0][j * (n - 1) / std::max(count - 1, 1)];
                if (!data)
                {
                    ++revision;
                    count = 0;
                    return;
                }
                for (int k = 0; k < steps; ++k)
                {
                    float value = data[k * wt.size / steps];
                    if (!std::isfinite(value))
                        value = 0;
                    changed |= samples[j][k] != value;
                    samples[j][k] = value;
                }
            }
        }
        if (changed)
            ++revision;
        if (changed && mode == 5)
            analyse();
        if (changed || pos != morph || lo != low || hi != high)
        {
            morph = pos;
            low = lo;
            high = hi;
            active = juce::roundToInt(pos * (count - 1));
            repaint();
        }
    }
    void recolour()
    {
        select.setColour(juce::TextButton::textColourOffId, ink);
        select.setColour(juce::TextButton::buttonColourId, rail);
    }
    void paint(juce::Graphics &g) override
    {
        if (!mode || !count)
            return;
        g.setColour(black);
        g.fillRect(0, 0, 300, mode == 7 ? 82 : 149);
        text(g, {4, 0, 162, 21},
             "Frame " + juce::String(frameNumber()) + " / " + juce::String(total), yellowText,
             juce::Justification::centredLeft);
        g.reduceClipRegion(0, 22, 300, 127);
        if (mode == 5)
        {
            for (int j = 0; j < count; ++j)
                for (int h = 0; h < 32; ++h)
                {
                    g.setColour((j == active ? mint : yellow).withAlpha(std::sqrt(spectrum[j][h])));
                    g.fillRect(float(h * 9 + 4), 24.f + j * 118.f / count, 8.f, 118.f / count);
                }
        }
        else
            for (int j = 0; j < count; ++j)
            {
                if (mode == 7 && j != active)
                    continue;
                float f = float(j) / std::max(1, count - 1);
                juce::Path p;
                for (int k = 0; k < steps; ++k)
                {
                    float t = k / float(steps - 1), a = juce::jlimit(-1.f, 1.f, samples[j][k]);
                    float x = 6 + 284 * t, y = 86 - a * 53;
                    switch (mode)
                    {
                    case 1:
                        x = 6 + 206 * t + 75 * f;
                        y = 121 - 74 * f - a * 23;
                        break;
                    case 2:
                        y = 125 - 80 * f - a * 20;
                        break;
                    case 3:
                    {
                        float angle = t * juce::MathConstants<float>::twoPi;
                        float radius = 22 + 22 * f + 13 * a;
                        x = 150 + radius * std::cos(angle);
                        y = 84 + radius * std::sin(angle);
                        break;
                    }
                    case 4:
                        x = 4 + (j % 6) * 49 + 45 * t;
                        y = 39 + (j / 6) * 30 - a * 13;
                        break;
                    case 7:
                        y = 52 - a * 26;
                        break;
                    default:
                        break;
                    }
                    if (k == 0)
                        p.startNewSubPath(x, y);
                    else
                        p.lineTo(x, y);
                }
                const bool reach = f >= low && f <= high;
                g.setColour(j == active ? yellow
                            : reach     ? mint.withAlpha(.38f)
                                        : yellow.withAlpha(mode == 6 ? .12f : .38f));
                g.strokePath(p, juce::PathStrokeType(j == active ? 1.9f : .85f));
            }
        g.setColour(mint);
        g.fillRect(5 + 287 * low, 145.f, 2 + 287 * (high - low), 2.f);
    }
};
} // namespace VectorUI
