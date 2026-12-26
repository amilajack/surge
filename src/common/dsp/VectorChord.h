// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>

namespace VectorUI
{
struct Chord
{
    int root{-1};
    const char *quality{""};
};

// A 12-bit pitch-class set ignores doubled notes. Prefer the bass root for
// ambiguous sets such as C6 and Am7, then try the other inversions.
inline Chord identifyChord(unsigned notes, int bass)
{
    struct Pattern
    {
        unsigned bits;
        const char *quality;
    };
    static constexpr Pattern patterns[]{
        {0x091, ""},     {0x089, "m"},    {0x049, "dim"}, {0x111, "aug"},  {0x085, "sus2"},
        {0x0a1, "sus4"}, {0x081, "5"},    {0x491, "7"},   {0x891, "maj7"}, {0x489, "m7"},
        {0x449, "m7b5"}, {0x249, "dim7"}, {0x291, "6"},   {0x289, "m6"},   {0x093, "add9"},
        {0x493, "9"},    {0x893, "maj9"}, {0x48b, "m9"}};
    for (int i = 0; i < 12; ++i)
    {
        int root = (bass + i) % 12;
        if (!(notes & (1u << root)))
            continue;
        const auto relative = ((notes | (notes << 12)) >> root) & 4095;
        for (auto pattern : patterns)
            if (pattern.bits == relative)
                return {root, pattern.quality};
    }
    return {};
}
} // namespace VectorUI
