// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include "SurgeGUIEditorTags.h"
#include "widgets/ModulatableControlInterface.h"

namespace VectorUI
{
inline const juce::Colour black{0xff0c0c0d}, panel{0xff262627}, rail{0xff19191a}, ink{0xffd4d4d7},
    muted{0xffa3a3ac}, yellow{0xffffc900}, mint{0xff5eead4};

inline void text(juce::Graphics &g, juce::Rectangle<int> r, const juce::String &str,
                 juce::Colour colour = ink, int align = juce::Justification::centred)
{
    g.setColour(colour);
    static auto inter = juce::Typeface::createSystemTypefaceFor(SurgeXTBinary::Inter_ttf,
                                                                SurgeXTBinary::Inter_ttfSize);
    g.setFont(juce::Font(juce::FontOptions(inter)).withHeight(12.f));
    g.drawFittedText(str, r.reduced(2, 0), align, 1, .8f);
}

// Use the same embedded typeface as the dials in worker and desktop builds.
class Button final : public juce::TextButton
{
  public:
    using juce::TextButton::TextButton;
    void paintButton(juce::Graphics &g, bool over, bool pressed) override
    {
        auto bg = findColour(buttonColourId);
        g.setColour(pressed ? bg.darker(.2f) : over ? bg.brighter(.12f) : bg);
        g.fillRect(getLocalBounds());
        VectorUI::text(g, getLocalBounds(), getButtonText(), findColour(textColourOffId));
        if (hasKeyboardFocus(false))
        {
            g.setColour(mint);
            g.drawRect(getLocalBounds(), 2);
        }
    }
};
struct Reach
{
    int count{};
    float low{}, high{}, keytrack{};
    bool operator==(const Reach &) const = default;
    void add(float depth, bool bipolar, bool key)
    {
        ++count;
        low += bipolar ? -std::abs(depth) : std::min(0.f, depth);
        high += bipolar ? std::abs(depth) : std::max(0.f, depth);
        if (key)
            keytrack += depth;
    }
};

class Macro final : public juce::Slider
{
  public:
    int destinations{-1};
    void paint(juce::Graphics &g) override
    {
        auto r = getLocalBounds();
        auto label = r.removeFromTop(18);
        if (destinations > 0)
            text(g, label.removeFromRight(16), juce::String(destinations), mint);
        text(g, label, getTitle(), muted);
        if (destinations == 0 && !isMouseOverOrDragging())
            text(g, r.withHeight(16).withY(getHeight() - 18), "Unused", muted);
        auto valueBounds = r.removeFromBottom(18);
        if (destinations != 0 || isMouseOverOrDragging())
            text(g, valueBounds, juce::String(juce::roundToInt(getValue() * 100)) + " %");
        for (int i = 0; i < 2; ++i)
        {
            auto c = r.getCentre().toFloat();
            juce::Path arc;
            arc.addCentredArc(c.x, c.y, 14, 14, 0, -2.45f,
                              -2.45f + 4.9f * (i ? float(getValue()) : 1.f), true);
            g.setColour(i ? yellow : black);
            g.strokePath(arc, juce::PathStrokeType(2));
        }
        if (hasKeyboardFocus(false))
        {
            g.setColour(mint);
            g.drawRect(getLocalBounds());
        }
    }
};

// The slider owns keyboard, accessibility and drag gestures. The adapter routes
// all edits, including context clicks, through the editor's parameter callbacks.
class Control final : public juce::Component,
                      public Surge::GUI::IComponentTagValue,
                      public Surge::Widgets::ModulatableControlInterface
{
    struct Dial final : juce::Slider
    {
        Control &owner;
        explicit Dial(Control &c) : owner(c) {}
        bool keyPressed(const juce::KeyPress &key) override
        {
            if (key == juce::KeyPress::returnKey)
            {
                owner.listener.controlModifierClicked(
                    &owner, juce::ModifierKeys::rightButtonModifier, false);
                return true;
            }
            const bool up = key == juce::KeyPress::upKey || key == juce::KeyPress::rightKey;
            if (up || key == juce::KeyPress::downKey || key == juce::KeyPress::leftKey)
            {
                setValue(getValue() + (up ? 1 : -1) * std::max(.01, getInterval()),
                         juce::sendNotificationSync);
                return true;
            }
            return Slider::keyPressed(key);
        }
        bool assigning{};
        void mouseDrag(const juce::MouseEvent &e) override
        {
            if (!assigning)
                Slider::mouseDrag(e);
        }
        void mouseUp(const juce::MouseEvent &e) override
        {
            if (!assigning)
                Slider::mouseUp(e);
            assigning = false;
        }
        void mouseDown(const juce::MouseEvent &e) override
        {
            assigning = !e.mods.isPopupMenu() && owner.assign && owner.assign(owner.parameter);
            if (assigning)
                return;
            if (e.mods.isPopupMenu())
            {
                owner.listener.controlModifierClicked(&owner, e.mods, false);
                return;
            }
            Slider::mouseDown(e);
        }
        void mouseEnter(const juce::MouseEvent &e) override
        {
            Slider::mouseEnter(e);
            owner.describe(owner.parameter);
        }
        void paint(juce::Graphics &g) override
        {
            auto bounds = getLocalBounds();
            if (hasKeyboardFocus(true))
            {
                g.setColour(mint);
                g.drawRect(bounds);
            }
            if (bounds.getHeight() < 45)
            {
                g.setColour(rail);
                g.fillRect(bounds.reduced(1));
                text(g, bounds.removeFromLeft(bounds.getWidth() / 2), owner.caption, muted);
                text(g, bounds, owner.parameter.get_display(), yellow);
                return;
            }
            auto label = bounds.removeFromTop(17);
            if (owner.routes.count)
                text(g, label.removeFromRight(15), juce::String(owner.routes.count), mint);
            text(g, label, owner.caption, muted);
            text(g, bounds.removeFromBottom(17), owner.parameter.get_display());
            const auto mid = bounds.getCentre().toFloat();
            const float radius = std::min(14.f, .42f * bounds.getHeight());
            auto arc = [&](float from, float to, juce::Colour colour, float r) {
                juce::Path p;
                p.addCentredArc(mid.x, mid.y, r, r, 0, from, to, true);
                g.setColour(colour);
                g.strokePath(p, juce::PathStrokeType(2.f));
            };
            const float end = -2.45f + 4.9f * float(getValue());
            arc(-2.45f, 2.45f, black, radius);
            arc(-2.45f, end, yellow, radius);
            if (owner.routes.low != owner.routes.high)
                arc(std::max(-2.45f, end + 4.9f * owner.routes.low),
                    std::min(2.45f, end + 4.9f * owner.routes.high), mint, radius + 3);
        }
    } dial{*this};

    Surge::GUI::IComponentTagValue::Listener &listener;
    Parameter &parameter;
    juce::String caption;
    std::function<void(Parameter &)> describe;
    Reach routes;
    bool editing{false};
    float value{};

  public:
    std::function<bool(Parameter &)> assign;
    Control(Surge::GUI::IComponentTagValue::Listener &l, Parameter &p, juce::String label,
            std::function<void(Parameter &)> hover)
        : listener(l), parameter(p), caption(label.isEmpty() ? juce::String(p.get_name()) : label),
          describe(std::move(hover))
    {
        dial.setTitle(p.get_full_name());
        dial.setWantsKeyboardFocus(true);
        dial.setName(p.get_full_name());
        dial.setSliderStyle(juce::Slider::RotaryVerticalDrag);
        dial.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
        dial.setRange(0., 1.,
                      p.valtype == vt_bool  ? 1.
                      : p.valtype == vt_int ? 1. / std::max(1, p.val_max.i - p.val_min.i)
                                            : .001);
        dial.setDoubleClickReturnValue(true, p.get_default_value_f01());
        dial.textFromValueFunction = [this](double x) {
            return juce::String(parameter.get_display(true, float(x)));
        };
        dial.onDragStart = [this] {
            editing = true;
            listener.controlBeginEdit(this);
        };
        dial.onDragEnd = [this] {
            listener.controlEndEdit(this);
            editing = false;
        };
        dial.onValueChange = [this] {
            if (!editing)
                listener.controlBeginEdit(this);
            value = float(dial.getValue());
            listener.valueChanged(this);
            if (!editing)
                listener.controlEndEdit(this);
            describe(parameter);
            dial.repaint();
        };
        addAndMakeVisible(dial);
        refresh();
    }
    Parameter &target() const { return parameter; }
    void beginGraphEdit()
    {
        editing = true;
        listener.controlBeginEdit(this);
    }
    void graphValue(float normalized)
    {
        dial.setValue(juce::jlimit(0.f, 1.f, normalized), juce::sendNotificationSync);
    }
    void endGraphEdit()
    {
        listener.controlEndEdit(this);
        editing = false;
    }
    void resized() override { dial.setBounds(getLocalBounds()); }
    uint32_t getTag() const override { return start_paramtags + parameter.id; }
    float getValue() const override { return value; }
    void setValue(float v) override
    {
        value = v;
        dial.setValue(v, juce::dontSendNotification);
    }
    void refresh(const Reach &current)
    {
        if (!(routes == current))
        {
            routes = current;
            dial.repaint();
        }
        refresh();
    }
    void refresh()
    {
        if (!editing && value != parameter.get_value_f01())
            setValue(parameter.get_value_f01());
    }
    IComponentTagValue *asControlValueInterface() override { return this; }
    juce::Component *asJuceComponent() override { return this; }
};
} // namespace VectorUI
