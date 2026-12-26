// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "dsp/VectorChord.h"
#include "UserDefaults.h"

namespace VectorUI
{
class Keys final : public juce::MidiKeyboardComponent
{
    SurgeStorage &storage;
    juce::Colour track;
  public:
    void setTrackColour(juce::Colour colour)
    {
        if (track != colour)
        {
            track = colour;
            repaint();
        }
    }
  private:
    std::array<float, 128> velocity{}, glow{};
    std::array<std::array<float, 128>, 120> trail{};
    unsigned cursor{};
    int palette{}, mode{};
    bool follow{};
    int first{24}, last{96};
    juce::String notes;

    void draw(int n, juce::Graphics &g, juce::Rectangle<float> r, bool down, bool over, bool dark)
    {
        auto base = dark ? black : juce::Colour(0xff414145);
        auto accent = yellow;
        switch (palette)
        {
        case 1:
            base = dark ? rail : panel;
            break;
        case 2:
            base = black;
            break;
        case 3:
            base = base.brighter((n / 12) % 2 ? .15f : 0.f);
            break;
        case 4:
            base = dark ? panel : muted;
            break;
        case 5:
            base = dark ? black : ink;
            break;
        case 6:
            accent = mint.interpolatedWith(yellow, glow[n]);
            break;
        case 8:
            if (!track.isTransparent())
                accent = track;
            break;
        case 7:
            accent = juce::Colour::fromHSV((n % 12) / 12.f, .68f, 1.f, 1.f);
            break;
        }
        auto v = down ? 1.f : velocity[n];
        auto fill = palette == 6 ? base.interpolatedWith(accent, glow[n] * .6f) : base;
        g.setColour(over ? fill.brighter(.17f) : fill);
        r = r.reduced(.7f, 0);
        g.fillRect(r);
        if (palette == 2)
        {
            g.setColour(muted);
            g.drawRect(r, 1.f);
        }
        if (v > 0)
        {
            g.setColour(accent);
            g.fillRect(r.withTop(r.getBottom() - r.getHeight() * (mode == 1 ? v : 1.f)));
        }
        if (n % 12 == 0)
            text(g, r.toNearestInt().removeFromBottom(16),
                 juce::MidiMessage::getMidiNoteName(n, true, true, 4),
                 (v > 0 || palette == 5 || palette == 4) ? black : ink);
    }
    void drawWhiteNote(int n, juce::Graphics &g, juce::Rectangle<float> r, bool d, bool h,
                       juce::Colour, juce::Colour) override
    {
        draw(n, g, r, d, h, false);
    }
    void drawBlackNote(int n, juce::Graphics &g, juce::Rectangle<float> r, bool d, bool h,
                       juce::Colour) override
    {
        draw(n, g, r, d, h, true);
    }
    void range(int low, int high)
    {
        first = low;
        last = high;
        int whites = 0;
        for (int n = low; n <= high; ++n)
            if (!juce::MidiMessage::isMidiNoteBlack(n))
                ++whites;
        setAvailableRange(low, high);
        setKeyWidth(1440.f / whites);
        setLowestVisibleKey(low);
    }

  public:
    Keys(juce::MidiKeyboardState &state, SurgeStorage &s)
        : MidiKeyboardComponent(state, horizontalKeyboard), storage(s)
    {
        palette = juce::jlimit(
            0, 8, Surge::Storage::getUserDefaultValue(&s, Surge::Storage::VectorKeyColour, 0));
        setScrollButtonsVisible(false);
        range(first, last);
    }
    const juce::String &readout() const { return notes; }
    void menu()
    {
        juce::PopupMenu m, colors;
        int i = 0;
        for (auto name : {"Device", "Piano roll", "Outline", "Octave bands", "Soft gray", "Light",
                          "Velocity heat", "Pitch hues", "Track color"})
        {
            colors.addItem(10 + i, name, i != 8 || !track.isTransparent(), i == palette);
            ++i;
        }
        m.addSubMenu("Key colors", colors);
        m.addItem(20, "Follow hands", true, follow);
        m.addSeparator();
        i = 0;
        for (auto name : {"Keys", "Velocity", "History", "Tuning", "Voice cells", "MPE channels"})
        {
            m.addItem(1 + i, name, true, i == mode);
            ++i;
        }
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this),
                        [self = juce::Component::SafePointer<Keys>(this)](int id) {
                            if (!self || !id)
                                return;
                            if (id == 20)
                            {
                                self->follow = !self->follow;
                                if (!self->follow)
                                    self->range(24, 96);
                            }
                            else if (id >= 10)
                            {
                                self->palette = id - 10;
                                Surge::Storage::updateUserDefaultValue(
                                    &self->storage, Surge::Storage::VectorKeyColour, id - 10);
                            }
                            else
                                self->mode = id - 1;
                            self->repaint();
                        });
    }
    void update(const LiveState &live)
    {
        std::array<float, 128> next{};
        unsigned mask = 0;
        int low = 128, high = -1;
        for (unsigned i = 0; i < live.frame.count; ++i)
        {
            const auto &v = live.voices[i];
            if (!v.gate || v.key >= 128)
                continue;
            next[v.key] = std::max(next[v.key], v.velocity);
            low = std::min(low, int(v.key));
            high = std::max(high, int(v.key));
            mask |= 1u << (v.key % 12);
        }
        bool dirty = next != velocity || mode >= 2;
        velocity = next;
        cursor = (cursor + 1) % trail.size();
        trail[cursor] = next;
        if (palette == 6)
            for (int n = 0; n < 128; ++n)
            {
                float previous = glow[n];
                glow[n] = std::max(next[n], std::max(0.f, previous - .025f));
                dirty |= previous != glow[n];
            }
        if (follow && high >= 0)
        {
            int l = std::max(0, low / 12 * 12 - 12), h = std::min(127, high / 12 * 12 + 24);
            if (l != first || h != last)
                range(l, h);
        }
        if (!dirty)
            return;
        notes.clear();
        auto chord = identifyChord(mask, low);
        if (chord.root >= 0)
        {
            notes = juce::MidiMessage::getMidiNoteName(chord.root, true, false, 4) + chord.quality;
            if (low % 12 != chord.root)
                notes += "/" + juce::MidiMessage::getMidiNoteName(low, true, false, 4);
            notes += "     ";
        }
        for (int n = low; n <= high; ++n)
            if (next[n] > 0)
                notes += juce::MidiMessage::getMidiNoteName(n, true, true, 4) + "  ";
        if (mode == 4 || mode == 5)
        {
            frame = live;
        }
        repaint();
    }
    LiveState frame{};
    void paintOverChildren(juce::Graphics &g) override
    {
        if (mode < 2)
            return;
        g.setColour(black.withAlpha(.82f));
        g.fillAll();
        if (mode == 4)
        {
            for (unsigned i = 0; i < frame.frame.count; ++i)
            {
                const auto &v = frame.voices[i];
                int x = int(i % 32) * 45, y = int(i / 32) * 34;
                g.setColour(v.scene ? mint : yellow);
                g.fillRect(x, y + 28, int(43 * juce::jlimit(0.f, 1.f, v.amp.level)), 3);
                text(g, {x, y, 44, 26},
                     juce::MidiMessage::getMidiNoteName(v.key, true, true, 4) + " " +
                         juce::String(v.amp.stage == 0   ? "A"
                                      : v.amp.stage == 1 ? "D"
                                      : v.amp.stage == 2 ? "S"
                                                         : "R"));
            }
            return;
        }
        if (mode == 5)
        {
            for (int i = 0; i < 16; ++i)
            {
                auto c = frame.frame.channels[i];
                int x = i * 90;
                text(g, {x, 0, 88, 18}, juce::String(i + 1));
                g.setColour(mint);
                g.fillRect(x, 22, int(86 * juce::jlimit(0.f, 1.f, c.pressure)), 7);
                g.setColour(yellow);
                g.fillRect(x, 35, int(86 * juce::jlimit(0.f, 1.f, c.timbre)), 7);
                g.setColour(ink);
                g.fillRect(x + 42 + int(40 * juce::jlimit(-1.f, 1.f, c.bend / 48.f)), 47, 3, 16);
            }
            return;
        }
        for (int n = first; n <= last; ++n)
        {
            int x = int(getRectangleForKey(n).getCentreX());
            if (mode == 2)
            {
                for (unsigned j = 0; j < trail.size(); ++j)
                {
                    float v = trail[(cursor + trail.size() - j) % trail.size()][n];
                    if (v > 0)
                    {
                        g.setColour(yellow.withAlpha(juce::jlimit(.1f, 1.f, v)));
                        g.fillRect(x - 4, 66 - int(j * 66 / trail.size()), 8, 2);
                    }
                }
            }
            else
            {
                auto hz = storage.currentTuning.frequencyForMidiNote(n);
                if (hz <= 0)
                    continue;
                int cents = juce::roundToInt(1200 * std::log2(hz / 440.) - 100 * (n - 69));
                int dy = juce::jlimit(-20, 20, cents);
                g.setColour(dy < 0 ? yellow : mint);
                g.fillRect(x - 4, 32 - std::max(0, dy), 8, std::abs(dy) + 1);
                text(g, {x - 17, juce::MidiMessage::isMidiNoteBlack(n) ? 0 : 50, 34, 17},
                     juce::String(cents));
            }
        }
    }
};
} // namespace VectorUI
