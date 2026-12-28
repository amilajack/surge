// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "dsp/VectorChord.h"
#include "UserDefaults.h"
#include "VectorSpectrum.h"
#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#endif

namespace VectorUI
{
#if defined(__EMSCRIPTEN__)
// Each sandboxed editor runs in its own worker. This is display state only.
inline unsigned projectPitchClasses{};
// The host's theme, as VectorUI::palette lists it. Returns how many were taken.
extern "C" EMSCRIPTEN_KEEPALIVE unsigned vector_theme(const char *hex)
{
    setPalette(hex);
    return paletteRevision;
}
extern "C" EMSCRIPTEN_KEEPALIVE unsigned vector_project_scale(int mask)
{
    if (mask >= 0 && mask <= 0xfff)
        projectPitchClasses = unsigned(mask);
    return projectPitchClasses;
}
#endif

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
    struct Point
    {
        float bend{}, pressure{}, timbre{};
        unsigned voice{};
        bool active{};
    };
    std::array<std::array<Point, 128>, 120> expression{};
    int tonic{}, scale{}, split{}, root{};
    unsigned projectMask{};
    bool followProject{true};
    unsigned cursor{};
    int palette{}, mode{};
    bool follow{}, hold{}, snap{true}, ownsAudio{};
    std::unique_ptr<Spectrum> analysis;
    struct Response
    {
        std::vector<juce::Point<float>> points;
        float note{};
    };
    std::array<Response, 2> response;
    std::array<float, 3> base{}, slopes{};
    bool hasMorph{};
    int latest{-1};
    float latestVelocity{};
    int sceneCounts[2]{};
    int first{24}, last{96};
    juce::String notes;

    void draw(int n, juce::Graphics &g, juce::Rectangle<float> r, bool down, bool over, bool dark)
    {
        // On a light palette `black` is the lightest color, so the keys trade
        // colors: the black ones stay the darker ones.
        if (lightPalette())
            dark = !dark;
        auto base = dark ? black : lightPalette() ? lifted(raised, .25f) : raised;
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
            base = lifted(base, (n / 12) % 2 ? .15f : 0.f);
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
        // Scale highlighting is visual only. All notes remain playable.
        constexpr unsigned masks[] = {0xfff, 0xab5, 0x5ad, 0x6ad, 0x295};
        const bool inScale = followProject && projectMask
                                 ? (projectMask & (1u << (n % 12))) != 0
                                 : (masks[scale] & (1u << ((n + 12 - tonic) % 12))) != 0;
        if (!inScale)
            base = base.interpolatedWith(black, .68f);
        auto v = velocity[n] > 0 ? velocity[n] : (down ? 1.f : 0.f);
        auto fill = palette == 6 ? base.interpolatedWith(accent, glow[n] * .6f) : base;
        g.setColour(over ? lifted(fill, .17f) : fill);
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
                 inkOn(v > 0 ? accent : fill));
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
        setKeyWidth(float(stripWidth) / whites);
        setLowestVisibleKey(low);
    }

  public:
    static constexpr int stripWidth = 912;
    Keys(juce::MidiKeyboardState &state, SurgeStorage &s)
        : MidiKeyboardComponent(state, horizontalKeyboard), storage(s)
    {
        palette = juce::jlimit(
            0, 8, Surge::Storage::getUserDefaultValue(&s, Surge::Storage::VectorKeyColour, 0));
        setScrollButtonsVisible(false);
        range(first, last);
    }
    const juce::String &readout() const { return notes; }
    int nearestKey(int x)
    {
        // Mapping sends mouse events to the panel, so JUCE's hit-tested
        // getNoteAndVelocityAtPosition would reject the entire keyboard.
        int best = first;
        float distance = std::numeric_limits<float>::max();
        for (int note = first; note <= last; ++note)
        {
            float d = std::abs(getRectangleForKey(note).getCentreX() - x);
            if (d < distance)
            {
                best = note;
                distance = d;
            }
        }
        return best;
    }
    bool mapping() const { return mode == 7; }
    void keyFollow(std::array<float, 3> values, std::array<float, 3> amounts, bool morph)
    {
        if (base == values && slopes == amounts && hasMorph == morph)
            return;
        base = values;
        slopes = amounts;
        hasMorph = morph;
        if (mode == 11)
            repaint();
    }
    bool filters() const { return mode == 9; }
    void setResponse(int index, float cutoff, const std::vector<juce::Point<float>> &points)
    {
        response[index] = {points, cutoff + 69.f};
        if (filters())
            repaint();
    }
    ~Keys() override
    {
        if (ownsAudio)
            storage.audioOut.unsubscribe();
    }
    void updateAudio(bool enabled, bool overlay, bool mixScope)
    {
#if defined(__EMSCRIPTEN__)
        if (projectMask != projectPitchClasses)
        {
            projectMask = projectPitchClasses;
            repaint();
        }
#endif
        // The oscilloscope owns the single-consumer FIFO for its entire lifetime.
        if (overlay || !enabled || (!mixScope && mode != 8 && mode != 10))
        {
            if (ownsAudio && !overlay)
                storage.audioOut.unsubscribe();
            if (ownsAudio)
                repaint();
            ownsAudio = false;
            return;
        }
        if (mixScope && mode != 8 && mode != 10)
        {
            if (!ownsAudio || !storage.audioOut.subscribed())
                storage.audioOut.subscribe();
            ownsAudio = true;
            storage.audioOut.popall();
            return;
        }
        if (!analysis)
            analysis = std::make_unique<Spectrum>();
        if (!ownsAudio || !storage.audioOut.subscribed())
        {
            analysis->reset();
            storage.audioOut.subscribe();
            ownsAudio = true;
        }
        auto data = storage.audioOut.popall();
        if (analysis->append(data.first.data(), data.second.data(), int(data.first.size()),
                             float(storage.samplerate)))
            repaint();
    }
    void mappingValues(int splitNote, int rootNote)
    {
        if (split != splitNote || root != rootNote)
        {
            split = splitNote;
            root = rootNote;
            if (mapping() || mode == 11)
                repaint();
        }
    }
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
        juce::PopupMenu tonics, scales;
        for (int t = 0; t < 12; ++t)
            tonics.addItem(30 + t, juce::MidiMessage::getMidiNoteName(t, true, false, 4), true,
                           t == tonic);
        i = 0;
        for (auto name : {"Chromatic", "Major", "Natural minor", "Dorian", "Major pentatonic"})
        {
            scales.addItem(50 + i, name, true, i == scale);
            ++i;
        }
        if (projectMask)
            m.addItem(23, "Follow project scale", true, followProject);
        m.addSubMenu("Key", tonics);
        m.addSubMenu("Scale", scales);
        m.addItem(20, "Follow hands", true, follow);
        m.addItem(21, "Hold peaks", true, hold);
        m.addItem(22, "Snap to keys", true, snap);
        m.addSeparator();
        i = 0;
        for (auto name : {"Keys", "Velocity", "History", "Tuning", "Voice cells", "MPE channels",
                          "Expression trails", "Map split and root", "Output spectrum",
                          "Filter response", "Stereo scope", "Key follow"})
        {
            m.addItem(100 + i, name, true, i == mode);
            ++i;
        }
        m.showMenuAsync(juce::PopupMenu::Options().withTargetComponent(this),
                        [self = juce::Component::SafePointer<Keys>(this)](int id) {
                            if (!self || !id)
                                return;
                            if (id >= 100)
                            {
                                self->mode = id - 100;
                                if (self->analysis)
                                    self->analysis->reset();
                            }
                            else if (id >= 30)
                            {
                                self->followProject = false;
                                if (id >= 50)
                                    self->scale = id - 50;
                                else
                                    self->tonic = id - 30;
                            }
                            else if (id == 23)
                                self->followProject = !self->followProject;
                            else if (id == 22)
                                self->snap = !self->snap;
                            else if (id == 21)
                            {
                                self->hold = !self->hold;
                                if (self->analysis)
                                    self->analysis->peaks = self->analysis->levels;
                            }
                            else if (id == 20)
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
                            self->setInterceptsMouseClicks(!(self->mapping() || self->filters()), false);
                            self->repaint();
                        });
    }
    void update(const LiveState &live)
    {
        std::array<float, 128> next{};
        auto &points = expression[(cursor + 1) % expression.size()];
        points.fill({});
        unsigned mask = 0, newest = 0;
        latest = -1;
        sceneCounts[0] = sceneCounts[1] = 0;
        int low = 128, high = -1;
        for (unsigned i = 0; i < live.frame.count; ++i)
        {
            const auto &v = live.voices[i];
            if (v.scene < 2)
                ++sceneCounts[v.scene];
            if (!v.gate || v.key >= 128)
                continue;
            if (latest < 0 || newest < v.id)
            {
                newest = v.id;
                latest = v.key;
                latestVelocity = v.velocity;
            }
            if (!points[v.key].active || v.id > points[v.key].voice)
                points[v.key] = {v.expression.bend, v.expression.pressure, v.expression.timbre,
                                 v.id, true};
            next[v.key] = std::max(next[v.key], v.velocity);
            low = std::min(low, int(v.key));
            high = std::max(high, int(v.key));
            mask |= 1u << (v.key % 12);
        }
        bool dirty = next != velocity || (mode == 1 || mode == 2 || (mode >= 4 && mode <= 6));
        for (int n = low; n <= high && !dirty; ++n)
            dirty = points[n].bend != expression[cursor][n].bend;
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
            // "C5" alone reads as a note an octave above middle C.
            if (juce::String(chord.quality) == "5")
                notes += " chord";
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
        auto xFor = [this](float note) {
            note = juce::jlimit(float(first), float(last), note);
            int n = int(note);
            auto a = getRectangleForKey(n).getCentreX();
            auto b = getRectangleForKey(std::min(n + 1, last)).getCentreX();
            return a + (b - a) * (note - n);
        };
        if (mode == 11)
        {
            g.fillAll(black.withAlpha(.7f));
            const char *labels[]{"Cutoff 1", "Morph 1", "Amp release"};
            juce::Colour colours[]{yellowText, mintText, ink};
            for (int i = 0; i < 3; ++i)
            {
                if (i == 1 && !hasMorph)
                    continue;
                juce::Path line;
                for (int n = first; n <= last; ++n)
                {
                    float value = juce::jlimit(0.f, 1.f, base[i] + slopes[i] * (n - root) / 12.f);
                    if (n == first)
                        line.startNewSubPath(xFor(n), 65.f - 44.f * value);
                    else
                        line.lineTo(xFor(n), 65.f - 44.f * value);
                }
                g.setColour(colours[i]);
                g.strokePath(line, juce::PathStrokeType(1.5f));
                text(g, {i * 170, 0, 170, 17}, juce::String(labels[i]) + "  " +
                     juce::String(100.f * slopes[i], 1) + "% / oct", colours[i]);
            }
            return;
        }
        if (mode == 8 || mode == 10)
        {
            g.fillAll(black.withAlpha(.73f));
            if (!analysis || !ownsAudio)
            {
                text(g, getLocalBounds(), "Monitoring in oscilloscope", muted);
                return;
            }
            if (mode == 10)
            {
                analysis->paintScope(g, getWidth(), getHeight());
                if (latest >= 0)
                    text(g, {6, 1, 150, 18},
                         juce::MidiMessage::getMidiNoteName(latest, true, true, 4) + "   Velocity " +
                             juce::String(juce::roundToInt(latestVelocity * 127)), ink);
                return;
            }
            for (int n = first; n <= last; ++n)
            {
                auto level = analysis->levels[n];
                float x = xFor(snap || level == 0 ? float(n) : analysis->positions[n]);
                g.setColour(velocity[n] > 0 ? yellow : mint);
                g.fillRect(x - 4.f, 68.f - level * 65, 8.f, level * 65);
                if (hold && analysis->peaks[n] > 0)
                {
                    g.setColour(ink);
                    g.fillRect(xFor(n) - 4.f, 66.f - analysis->peaks[n] * 65, 8.f, 2.f);
                }
            }
            if (analysis->loudest >= 0)
            {
                float hz = 440.f * std::exp2((analysis->loudest - 69.f) / 12.f);
                g.setColour(black.withAlpha(.9f));
                g.fillRect(0, 0, 240, 20);
                text(g, {0, 0, 240, 20},
                     "Loudest  " + juce::MidiMessage::getMidiNoteName(
                         juce::roundToInt(analysis->loudest), true, true, 4) +
                         "     " + juce::String(hz, 1) + " Hz     " +
                         juce::String(analysis->levelDb, 1) + " dB");
            }
            return;
        }
        if (filters())
        {
            g.fillAll(black.withAlpha(.62f));
            for (int i = 0; i < 2; ++i)
            {
                auto &r = response[i];
                auto colour = i ? mint : yellow;
                juce::Path trace;
                bool started = false;
                for (auto pt : r.points)
                {
                    if (pt.x < first || pt.x > last)
                        continue;
                    float y = juce::jlimit(2.f, 66.f, 20.f - pt.y);
                    if (!started)
                        trace.startNewSubPath(xFor(pt.x), y);
                    else
                        trace.lineTo(xFor(pt.x), y);
                    started = true;
                }
                g.setColour(colour);
                g.strokePath(trace, juce::PathStrokeType(1.6f));
                int x = int(xFor(r.note));
                g.drawVerticalLine(x, 0, 68);
                juce::Rectangle<int> tag{juce::jlimit(0, getWidth() - 96, x - 48), i ? 46 : 2, 96, 20};
                g.fillRect(tag);
                text(g, tag,
                     "F" + juce::String(i + 1) + "  " +
                         (r.points.empty()
                              ? juce::String("Off")
                              : juce::String(440.f * std::exp2((r.note - 69.f) / 12.f), 1) + " Hz"),
                     inkOn(colour));
            }
            return;
        }
        if (mode < 2)
        {
            if (mode == 1)
                for (int sc = 0; sc < 2; ++sc)
                {
                    int x = sc ? getWidth() - 100 : 0;
                    g.setColour(black);
                    g.fillRect(x, 0, 100, 17);
                    text(g, {x, 0, 100, 17},
                         juce::String(sc ? "B   " : "A   ") + juce::String(sceneCounts[sc]) +
                             " voices",
                         sc ? mintText : yellowText);
                }
            for (int n = first; n <= last; ++n)
                if (velocity[n] > 0)
                {
                    float x = xFor(n + expression[cursor][n].bend);
                    g.setColour(black);
                    g.fillEllipse(x - 5, 2.f, 10.f, 10.f);
                    g.setColour(mint);
                    g.fillEllipse(x - 3, 4.f, 6.f, 6.f);
                }
            return;
        }
        if (mapping())
        {
            auto x = int(xFor(split));
            g.setColour(yellow);
            g.fillRect(0, 0, x, 4);
            g.setColour(mint);
            g.fillRect(x, 0, getWidth() - x, 4);
            for (int row = 0; row < 2; ++row)
            {
                int n = row ? root : split;
                int y = row * 34 + 6, cx = int(xFor(n));
                juce::Rectangle<int> tag{juce::jlimit(0, getWidth() - 90, cx - 45), y, 90, 21};
                g.setColour(row ? mint : yellow);
                g.fillRect(tag);
                g.fillRect(cx - 1, y, 2, 28);
                text(g, tag,
                     juce::String(row ? "Root " : "Split ") +
                         juce::MidiMessage::getMidiNoteName(n, true, true, 4),
                     inkOn(row ? mint : yellow));
            }
            return;
        }
        g.setColour(black.withAlpha(.82f));
        g.fillAll();
        if (mode == 6)
        {
            for (int n = first; n <= last; ++n)
                for (unsigned age = 1; age < expression.size(); ++age)
                {
                    unsigned i = (cursor + expression.size() - age) % expression.size();
                    auto &a = expression[i][n];
                    auto &b = expression[(i + 1) % expression.size()][n];
                    if (!a.active || !b.active || a.voice != b.voice)
                        continue;
                    auto colour = yellow.interpolatedWith(mint, juce::jlimit(0.f, 1.f, b.timbre));
                    g.setColour(colour.withAlpha(1.f - float(age) / expression.size()));
                    float y = getHeight() * (1.f - float(age) / expression.size());
                    g.drawLine(xFor(n + a.bend), y, xFor(n + b.bend), y + 1,
                               1.f + 6.f * juce::jlimit(0.f, 1.f, b.pressure));
                }
            return;
        }
        if (mode == 4)
        {
            for (unsigned i = 0; i < frame.frame.count; ++i)
            {
                const auto &v = frame.voices[i];
                int x = int(i % 32) * getWidth() / 32, y = int(i / 32) * 34;
                int width = getWidth() / 32 - 1;
                g.setColour(v.scene ? mint : yellow);
                g.fillRect(x, y + 28, int(width * juce::jlimit(0.f, 1.f, v.amp.level)), 3);
                text(g, {x, y, width, 14},
                     juce::MidiMessage::getMidiNoteName(v.key, true, true, 4));
                text(g, {x, y + 13, width, 14},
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
                int width = getWidth() / 16;
                int x = i * width;
                text(g, {x, 0, width - 2, 18}, juce::String(i + 1));
                g.setColour(mint);
                g.fillRect(x, 22, int((width - 4) * juce::jlimit(0.f, 1.f, c.pressure)), 7);
                g.setColour(yellow);
                g.fillRect(x, 35, int((width - 4) * juce::jlimit(0.f, 1.f, c.timbre)), 7);
                g.setColour(ink);
                g.fillRect(x + width / 2 +
                               int((width / 2 - 3) * juce::jlimit(-1.f, 1.f, c.bend / 48.f)),
                           47, 3, 16);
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
