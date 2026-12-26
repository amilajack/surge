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
    g.setFont(juce::Font(juce::FontOptions(inter)).withHeight(13.8f));
    g.drawFittedText(str, r.reduced(2, 0), align, 1, .8f);
}

// Use the same embedded typeface as the dials in worker and desktop builds.
class Button final : public juce::TextButton
{
  public:
    using juce::TextButton::TextButton;
    int shape{-1};
    bool hideWhenIdle{};

    void paintButton(juce::Graphics &g, bool over, bool pressed) override
    {
        auto bg = findColour(buttonColourId);
        g.setColour(pressed ? bg.darker(.2f) : over ? bg.brighter(.12f) : bg);
        g.fillRect(getLocalBounds());
        if (hideWhenIdle && !over && !pressed && !hasKeyboardFocus(false))
            return;
        auto r = getLocalBounds();
        auto fg = findColour(textColourOffId);
        if (getY() < 10 && getX() >= 108 && getRight() <= 394)
        {
            g.setColour(bg == yellow ? black : muted);
            g.fillEllipse(getWidth() * .5f - 2.5f, 6.f, 5.f, 5.f);
            r.removeFromTop(10);
        }
        auto title = getTitle();
        auto x = r.getCentreX(), y = r.getCentreY();
        g.setColour(fg);
        if (shape >= 0)
        {
            juce::Path wave;
            for (int k = 0; k <= 12; ++k)
            {
                float u = k / 12.f;
                float v = 0;
                switch (shape)
                {
                case lt_sine:
                    v = std::sin(u * juce::MathConstants<float>::twoPi);
                    break;
                case lt_tri:
                    v = 1 - 4 * std::abs(.5f - u);
                    break;
                case lt_square:
                    v = k < 6 ? 1 : -1;
                    break;
                case lt_ramp:
                    v = u * 2 - 1;
                    break;
                case lt_noise:
                    v = std::sin(4.2f * k);
                    break;
                case lt_snh:
                    v = k < 4 ? -.6f : k < 9 ? .7f : 0;
                    break;
                case lt_envelope:
                    v = k < 3 ? u * 6 - 1 : 1 - 2 * u;
                    break;
                case lt_stepseq:
                    v = k / 4 - 1;
                    break;
                case lt_mseg:
                    v = std::cos(u * 9.f) * u;
                    break;
                default:
                    v = u * u * 2 - 1;
                }
                if (!k)
                    wave.startNewSubPath(x - 6.f, y - 4 * v);
                else
                    wave.lineTo(x - 6.f + k, y - 4 * v);
            }
            g.strokePath(wave, juce::PathStrokeType(1.5f));
        }
        else if (title == "More")
            for (int i = -1; i <= 1; ++i)
                g.fillEllipse(x - 1.25f, y + i * 4.f - 1.25f, 2.5f, 2.5f);
        else if (title == "Undo" || title == "Redo")
        {
            float d = title == "Undo" ? 1.f : -1.f;
            juce::Path arrow;
            arrow.startNewSubPath(x - 2 * d, y - 6.f);
            arrow.lineTo(x - 5 * d, y - 3.f);
            arrow.lineTo(x - 2 * d, y);
            arrow.startNewSubPath(x - 5 * d, y - 3.f);
            arrow.cubicTo(x + 8 * d, y - 5.f, x + 8 * d, y + 6.f, x, y + 4.f);
            g.strokePath(arrow, juce::PathStrokeType(1.5f));
        }
        else if (title == "Save")
        {
            g.drawRect(x - 5, y - 5, 11, 11);
            g.fillRect(x - 3, y - 5, 6, 4);
            g.drawRect(x - 3, y + 1, 7, 5);
        }
        else
            VectorUI::text(g, r, getButtonText(), fg);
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

class Wheel final : public juce::Slider
{
  public:
    void paint(juce::Graphics &g) override
    {
        auto r = getLocalBounds().reduced(6, 2);
        g.setColour(black);
        g.fillRect(r);
        g.setColour(hasKeyboardFocus(true) ? mint : yellow);
        int y = r.getY() + juce::roundToInt((1. - valueToProportionOfLength(getValue())) *
                                            (r.getHeight() - 5));
        g.fillRoundedRectangle(float(r.getX() + 2), float(y), float(r.getWidth() - 4), 5.f, 1.5f);
    }
};

class Macro final : public juce::Slider
{
  public:
    int destinations{-1};
    void paint(juce::Graphics &g) override
    {
        auto r = getLocalBounds();
        auto label = r.removeFromTop(20);
        text(g, label.reduced(4, 0), getTitle(), ink, juce::Justification::centredLeft);
        auto readout = r.removeFromRight(45);
        text(g, readout.removeFromTop(21), juce::String(juce::roundToInt(getValue() * 100)) + " %");
        if (destinations > 0)
        {
            g.setColour(mint);
            g.fillEllipse(readout.getCentreX() - 6.f, float(readout.getY()), 12.f, 12.f);
            text(g, readout.withHeight(12), juce::String(destinations), black);
        }
        else
            text(g, readout.withHeight(16), "Unused", muted);
        for (int i = 0; i < 2; ++i)
        {
            juce::Path arc;
            arc.addCentredArc(r.getCentreX(), r.getY() + 18, 12, 12, 0, -2.45f,
                              -2.45f + 4.9f * (i ? float(getValue()) : 1.f), true);
            g.setColour(i ? yellow : black);
            g.strokePath(arc, juce::PathStrokeType(2.6f));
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
            if (owner.parameter.valtype == vt_bool && getHeight() < 45)
            {
                assigning = true;
                setValue(getValue() < .5 ? 1. : 0., juce::sendNotificationSync);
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
            auto display = juce::String(owner.parameter.get_display())
                               .replace(" semitones", " st")
                               .replace(" semitone", " st")
                               .replace(" cents", " ct")
                               .replace(" voices", " v")
                               .replace(" voice", " v");
            display =
                display.replace("0.00 % (Center)", "Center").replace("0 % (Center)", "Center");
            if (display.startsWith("0.00 "))
                display = "0 " + display.substring(5);

            if (hasKeyboardFocus(true))
            {
                g.setColour(mint);
                g.drawRect(bounds);
            }
            if (bounds.getHeight() < 45 && owner.parameter.valtype == vt_bool)
            {
                bool on = getValue() >= .5;
                g.setColour(on ? yellow : rail);
                g.fillRect(bounds.reduced(1));
                text(g, bounds, owner.caption, on ? black : ink);
                return;
            }
            if (bounds.getHeight() < 45)
            {
                g.setColour(rail);
                g.fillRect(bounds.reduced(1));
                if (owner.caption == "Type" || owner.caption == "Effect")
                {
                    auto arrow = bounds.removeFromRight(17).getCentre();
                    g.setColour(muted);
                    g.drawLine(arrow.x - 4, arrow.y - 2, arrow.x, arrow.y + 2, 1.4f);
                    g.drawLine(arrow.x, arrow.y + 2, arrow.x + 4, arrow.y - 2, 1.4f);
                    text(g, bounds, display, ink, juce::Justification::centredLeft);
                    return;
                }
                if (bounds.getWidth() <= 49)
                {
                    text(g, bounds, display, yellow);
                    return;
                }
                auto labelWidth = owner.caption.length() <= 2 ? 17 : bounds.getWidth() * 43 / 100;
                text(g, bounds.removeFromLeft(labelWidth), owner.caption, muted);
                text(g, bounds, display, yellow);
                return;
            }
            auto label = bounds.removeFromTop(16);
            if (owner.routes.count)
            {
                auto badge = label.removeFromRight(14);
                g.setColour(mint);
                g.fillEllipse(badge.getCentreX() - 6.f, 2.f, 12.f, 12.f);
                text(g, badge, juce::String(owner.routes.count), black);
            }
            text(g, label, owner.caption, muted);
            text(g, bounds.removeFromBottom(17), display);
            const auto mid = bounds.getCentre().toFloat();
            const float radius = std::min(12.5f, .42f * bounds.getHeight());
            auto arc = [&](float from, float to, juce::Colour colour, float r) {
                juce::Path p;
                p.addCentredArc(mid.x, mid.y, r, r, 0, from, to, true);
                g.setColour(colour);
                g.strokePath(p, juce::PathStrokeType(2.6f));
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
        caption = caption.replace("Skew Vertical", "Skew V")
                      .replace("Skew Horizontal", "Skew H")
                      .replace("Waveshaper", "Shaper")
                      .replace("Unison Detune", "Detune")
                      .replace("Unison Voices", "Voices")
                      .replace("Keytrack Root", "Root")
                      .replace("Filter Balance", "Balance")
                      .replace("Osc Drift", "Drift")
                      .replace("Velocity > Volume", "Vel gain")
                      .replace("Waveshaper Drive", "Drive")
                      .replace("FEG Mod Amount", "Env depth")
                      .replace("Start Phase", "Phase")
                      .replace("Attack Shape", "Attack")
                      .replace("Decay Shape", "Decay")
                      .replace("Release Shape", "Release");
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
