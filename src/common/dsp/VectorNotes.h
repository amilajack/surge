// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cstdint>

namespace VectorUI
{
// Keep incoming and sounding keys separate. Each note-off uses the transposition
// from its own note-on, including after automation or a change of patch.
class NoteMap
{
    struct Entry
    {
        int32_t id{-1};
        int16_t channel{}, input{}, output{};
        int8_t velocity{};
        bool held{};
    };
    std::array<Entry, 256> notes{};
    unsigned count{}, down{};

    template <class Release> void pop(unsigned i, Release release)
    {
        const auto note = notes[i];
        notes[i] = notes[--count];
        if (note.held)
            --down;
        if (note.output >= 0)
            release(note.channel, note.output, note.velocity, note.id);
    }

  public:
    void reset() noexcept { count = down = 0; }
    template <class Release> void flush(Release release)
    {
        if (count == down)
            return;
        for (unsigned i = count; i-- > 0;)
            if (!notes[i].held)
                pop(i, release);
    }
    template <class Release>
    int start(int channel, int key, int32_t id, int transpose, bool latch, Release release)
    {
        if (!latch || !down)
            flush(release);
        // No bookkeeping for a session which has never used either feature.
        if (!latch && !transpose && !count)
            return key;
        if (count == notes.size())
            pop(0, release);
        int output = key + transpose;
        if (output < 0 || output > 127)
            output = -1;
        notes[count++] = {id, int16_t(channel), int16_t(key), int16_t(output), 0, true};
        ++down;
        return output;
    }
    template <class Release>
    bool stop(int channel, int key, int32_t id, int velocity, bool latch, Release release)
    {
        bool matched = false;
        for (unsigned i = count; i-- > 0;)
        {
            auto &note = notes[i];
            if ((channel >= 0 && channel != note.channel) || (key >= 0 && key != note.input) ||
                (id >= 0 && id != note.id))
                continue;
            matched = true;
            note.velocity = int8_t(velocity);
            if (latch)
            {
                if (note.held)
                    --down;
                note.held = false;
            }
            else
                pop(i, release);
        }
        return matched;
    }
    int sounding(int channel, int key, int32_t id) const
    {
        for (unsigned i = count; i-- > 0;)
        {
            auto &n = notes[i];
            if ((channel < 0 || n.channel == channel) && n.input == key && (id < 0 || n.id == id))
                return n.output;
        }
        return key;
    }
};
} // namespace VectorUI
