// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "SkinSupport.h"
#include <cstring>

// The editor's colors. A host that has a theme of its own can replace them all
// at once (vector_theme); without one, the device palette below stays.
namespace VectorUI
{
inline juce::Colour black{0xff0c0c0d}, rail{0xff19191a}, panel{0xff262627}, raised{0xff414145},
    selection{0xff334155}, ink{0xffd4d4d7}, muted{0xffa3a3ac}, yellow{0xffffc900},
    yellowText{0xffffc900}, mint{0xff5eead4}, mintText{0xff5eead4}, signal{0xff00d6a0},
    error{0xffff8585}, number{0xffa9bcff}, string{0xffffab83};

// The order in which vector_theme takes them (web/wclap/ui/index.html).
inline juce::Colour *const palette[]{&black,      &rail,  &panel,    &raised, &selection,
                                     &ink,        &muted, &yellow,   &yellowText, &mint,
                                     &mintText,   &signal, &error,   &number, &string};
// Counts the palettes received; 0 while the editor has its own.
inline unsigned paletteRevision{};

// Six hex digits for each color and nothing else, or the palette is kept.
inline bool setPalette(const char *hex)
{
    constexpr size_t digits = 6 * std::size(palette);
    if (!hex || std::strlen(hex) != digits ||
        std::strspn(hex, "0123456789abcdefABCDEF") != digits)
        return false;
    for (auto *colour : palette)
    {
        *colour = juce::Colour(
            0xff000000u | juce::uint32(juce::String(hex, 6).getHexValue32()));
        hex += 6;
    }
    ++paletteRevision;
    return true;
}

// Whether the surfaces are lighter than the text on them.
inline bool lightPalette() { return black.getPerceivedBrightness() > ink.getPerceivedBrightness(); }

// Whichever of the darkest and lightest colors reads better on `fill`.
inline juce::Colour inkOn(juce::Colour fill)
{
    auto luminance = [](juce::Colour c) {
        auto linear = [](float v) {
            return v <= .04045f ? v / 12.92f : std::pow((v + .055f) / 1.055f, 2.4f);
        };
        return .2126f * linear(c.getFloatRed()) + .7152f * linear(c.getFloatGreen()) +
               .0722f * linear(c.getFloatBlue()) + .05f;
    };
    auto contrast = [&](juce::Colour c) {
        const float a = luminance(c), b = luminance(fill);
        return a > b ? a / b : b / a;
    };
    return contrast(black) >= contrast(ink) ? black : ink;
}

// A fill under the pointer. Moving toward the text shows on light surfaces too.
inline juce::Colour lifted(juce::Colour fill, float amount = .13f)
{
    return fill.interpolatedWith(ink, amount);
}

// Whether a host's theme colors what `skin` draws: skins other than the built-in
// one have no vector.base and keep their own colors.
inline bool themed(const Surge::GUI::Skin::ptr_t &skin)
{
    return paletteRevision && skin && skin->hasColor("vector.base");
}

// Menus and overlays read their colors from the built-in skin
// (resources/surge-xt/memory-skin.xml).
inline void paintSkin(const Surge::GUI::Skin::ptr_t &skin)
{
    if (!themed(skin))
        return;
    const std::pair<const char *, juce::Colour> colours[]{
        {"vector.base", black},
        {"vector.rail", rail},
        {"vector.panel", panel},
        {"vector.raised", raised},
        {"vector.border", lifted(raised, .17f)},
        {"vector.ink", ink},
        {"vector.muted", muted},
        {"vector.accent", yellow},
        {"vector.accent.text", yellowText},
        {"vector.accent.on", inkOn(yellow)},
        {"vector.mod", mint},
        {"vector.mod.text", mintText},
        {"vector.error", error},
        {"vector.number", number},
        {"vector.string", string},
        {"vector.step", black.interpolatedWith(rail, .5f)},
        {"vector.highlight", lifted(raised, .08f)},
        {"editor.overlay.background", black.withAlpha(juce::uint8(0xc8))},
        {"msegeditor.fill.gradient.start", yellow.withAlpha(juce::uint8(0x55))},
        {"msegeditor.fill.gradient.end", yellow.withAlpha(juce::uint8(0x08))},
        {"msegeditor.loop.region.fill", mint.withAlpha(juce::uint8(0x20))},
        {"msegeditor.grid.primary", ink.withAlpha(juce::uint8(0x42))},
        {"msegeditor.grid.secondary.horizontal", ink.withAlpha(juce::uint8(0x1c))},
        {"msegeditor.grid.secondary.vertical", ink.withAlpha(juce::uint8(0x1c))}};
    for (auto &[id, colour] : colours)
        skin->setColor(id, colour);
}
} // namespace VectorUI
