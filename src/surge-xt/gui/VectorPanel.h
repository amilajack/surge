// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
#include <numeric>
#include "SurgeXTBinary.h"
#include "VectorControl.h"
#include "VectorKeys.h"
#include "VectorEffects.h"
#include "VectorTable.h"
#include "VectorSources.h"
#include "sst/filters/FilterPlotter.h"

namespace VectorUI
{
class Panel final : public juce::Component
{
    SurgeGUIEditor &editor;
    SurgeSynthesizer &engine;
    Keys keys;
    Wheel pitchWheel, modWheel;
    std::array<juce::String, 3> destinations;
    std::array<float, 3> depths{};
    int targetSource{};
    bool sustain{};
    Sources sources;
    LiveState live{};
    double liveTime{}, meterTime{}, readoutTime{};
    std::array<float, 2> meters{};
    float heldPeak{}, heldRms{};
    std::array<juce::String, 3> readouts{"0", "-inf dB", "-inf dB"};
    bool sounding{};

    // The voice whose modulation the plots follow. Match vector-motion.js:
    // prefer a held note to a more recent release tail.
    const Voice *followed() const
    {
        const Voice *best = nullptr;
        for (unsigned j = 0; j < live.frame.count; ++j)
        {
            const auto &v = live.voices[j];
            if (v.scene == editor.current_scene &&
                (!best || v.gate > best->gate || (v.gate == best->gate && v.id > best->id)))
                best = &v;
        }
        return best;
    }
    static float meterLevel(float gain)
    {
        return juce::jlimit(0.f, 1.f, 1.f + juce::Decibels::gainToDecibels(gain) / 60.f);
    }
    // Bars rise at once and fall 26 dB per second. Numbers change ten times a
    // second and show the highest level since the last change.
    void updateMeters(double now)
    {
        const float fall = float(std::min(100., now - meterTime)) * (26.f / 60.f / 1000.f);
        meterTime = now;
        for (int i = 0; i < 2; ++i)
        {
            const float next = std::max(meterLevel(live.frame.peak[i]), meters[i] - fall);
            if (int(28 * next) != int(28 * meters[i]))
                repaint(1365, 0, 44, 44);
            meters[i] = next;
        }
        heldPeak = std::max({heldPeak, live.frame.peak[0], live.frame.peak[1]});
        heldRms = std::max({heldRms, live.frame.rms[0], live.frame.rms[1]});
        if (now - readoutTime < 100)
            return;
        readoutTime = now;
        const bool playing = heldPeak > 1e-5f;
        if (sounding != playing)
        {
            sounding = playing;
            if (page == 1)
                repaint(736, 705, 680, 19);
        }
        auto level = [](float gain) {
            return gain > 1e-5f ? juce::String(juce::Decibels::gainToDecibels(gain), 1) + " dB"
                                : juce::String("-inf dB");
        };
        std::array<juce::String, 3> next{juce::String(int(live.frame.count)), level(heldRms),
                                         level(heldPeak)};
        heldPeak = heldRms = 0;
        if (next != readouts)
        {
            readouts = std::move(next);
            repaint(980, 902, 460, 22);
        }
    }
    static inline const LiveState silent{};
    std::vector<std::unique_ptr<Control>> controls;
    std::vector<std::unique_ptr<juce::TextButton>> buttons;
    using Rect = juce::Rectangle<int>;
    struct Section
    {
        Rect bounds;
        juce::String label;
    };
    std::vector<Section> sections;
    juce::String status;
    int page{}, envelope{}, lfo{}, rack{}, filter{};
    bool pending{};
    juce::TextButton *patchButton{};

    template <class Function>
    juce::TextButton *button(Rect r, juce::String name, Function action, bool selected = false)
    {
        auto &b = *buttons.emplace_back(std::make_unique<Button>(name));
        b.setTitle(name);
        b.setColour(juce::TextButton::buttonColourId, selected ? yellow : rail);
        b.setColour(juce::TextButton::textColourOffId, selected ? inkOn(yellow) : ink);
        b.setBounds(r.reduced(1));
        b.onClick = action;
        addAndMakeVisible(b);
        return &b;
    }
    void control(Rect r, Parameter &p, juce::String label = {})
    {
        if (p.ctrltype == ct_none)
            return;
        auto &c = *controls.emplace_back(
            std::make_unique<Control>(editor, p, label, [this](Parameter &param) {
                status = juce::String(param.get_full_name()) + "   " + param.get_display();
                auto &r = reach[param.id];
                if (r.count)
                    status += "     Routes " + juce::String(r.count) + "     " +
                              juce::String(100.f * r.low, 1) + "% to +" +
                              juce::String(100.f * r.high, 1) + "%";
                repaint(0, 902, 980, 22);
            }));
        c.assign = [this](Parameter &target) { return assign(target); };
        c.setBounds(r.reduced(1));
        addAndMakeVisible(c);
    }
    void row(Rect r, std::initializer_list<Parameter *> params)
    {
        int i = 0;
        for (auto *p : params)
        {
            auto left = int(i * r.getWidth() / params.size());
            auto right = int(++i * r.getWidth() / params.size());
            control({r.getX() + left, r.getY(), right - left, r.getHeight()}, *p);
        }
    }
    void section(Rect r, juce::String label) { sections.push_back({r, label}); }
    void osc(SurgeSceneStorage &s)
    {
        section({0, 46, 94, 398}, "RING");
        section({1004, 46, 94, 398}, "NOISE");
        auto channel = [&](int x, int y, Parameter &route, Parameter &mute, Parameter &solo) {
            control({x, y, 44, 23}, route);
            control({x + 44, y, 25, 23}, mute, "M");
            control({x + 69, y, 25, 23}, solo, "S");
        };
        channel(0, 70, s.route_ring_12, s.mute_ring_12, s.solo_ring_12);
        channel(0, 256, s.route_ring_23, s.mute_ring_23, s.solo_ring_23);
        control({0, 144, 94, 85}, s.level_ring_12, "1 x 2");
        control({0, 332, 94, 85}, s.level_ring_23, "2 x 3");
        control({1004, 70, 94, 23}, s.noise_colour, "Color");
        control({1004, 157, 94, 84}, s.level_noise, "Level");
        channel(1004, 253, s.route_noise, s.mute_noise, s.solo_noise);
        control({1004, 326, 94, 92}, s.level_pfg, "Pre gain");
        Parameter *levels[]{&s.level_o1, &s.level_o2, &s.level_o3};
        Parameter *routes[]{&s.route_o1, &s.route_o2, &s.route_o3};
        Parameter *mutes[]{&s.mute_o1, &s.mute_o2, &s.mute_o3};
        Parameter *solos[]{&s.solo_o1, &s.solo_o2, &s.solo_o3};
        for (int i = 0; i < 3; ++i)
        {
            int x = 94 + i * 303;
            auto &o = s.osc[i];
            section({x, 46, 303, 398}, "OSC " + juce::String(i + 1));
            control({x + 51, 46, 158, 24}, o.type, "Type");
            channel(x + 209, 46, *routes[i], *mutes[i], *solos[i]);
            // Mirror the first two parameters in the quick-edit row.
            control({x, 70, 158, 23}, o.p[0]);
            control({x + 158, 70, 145, 23}, o.p[1]);
            control({x, 93, 89, 23}, o.octave, "OCT");
            control({x + 89, 93, 119, 23}, o.pitch, "PITCH");
            control({x + 208, 93, 43, 23}, o.keytrack, "Key");
            control({x + 251, 93, 52, 23}, o.retrigger, "Retrig");
            control({x, 286, 159, 22}, o.p[5]);
            control({x + 159, 286, 144, 22}, o.p[6]);
            for (int k = 0; k < n_osc_params; ++k)
                control({x + k % 4 * 75, 309 + k / 4 * 67, 75, 67}, o.p[k]);
            control({x + 225, 376, 75, 67}, *levels[i], "Level");
        }
        auto &f = s.filterunit[filter];
        section({1098, 46, 342, 398}, "");
        for (int i = 0; i < 2; ++i)
            button(
                {1099 + i * 75, 46, 75, 24}, "FILTER " + juce::String(i + 1),
                [this, i] {
                    filter = i;
                    pending = true;
                },
                filter == i);
        control({1250, 46, 93, 24}, s.f2_cutoff_is_offset, "F2 offset");
        control({1343, 46, 96, 24}, s.f2_link_resonance, "Link res");
        control({1098, 70, 198, 24}, f.type, "Type");
        control({1296, 70, 144, 24}, f.subtype, "Type");
        control({1098, 94, 180, 23}, s.filterblock_configuration, "CONFIG");
        control({1278, 94, 162, 23}, s.filterunit[1 - filter].type, filter ? "F1" : "F2");
        control({1098, 286, 148, 22}, f.cutoff, "CUTOFF");
        control({1246, 286, 98, 22}, f.keytrack, "TRACK");
        control({1344, 286, 96, 22}, f.envmod, "ENV");
        row({1098, 309, 342, 67},
            {&f.cutoff, &f.resonance, &f.envmod, &f.keytrack, &s.filter_balance});
        control({1100, 385, 138, 29}, s.wsunit.type, "Shaper");
        row({1238, 376, 202, 67}, {&s.wsunit.drive, &s.feedback, &s.lowcut});
        section({0, 444, 186, 358}, "MACROS");
        for (int i = 0; i < 8; ++i)
        {
            auto &slider = *macros[i];
            auto name = juce::String(engine.storage.getPatch().CustomControllerLabel[i]);
            slider.setTitle(juce::String(i + 1) + "  " +
                            (name.isEmpty() || name == "-" ? "Macro" : name));
            slider.setBounds((i % 2) * 93 + 1, 474 + (i / 2) * 82, 91, 78);
            slider.setVisible(true);
        }
        section({186, 444, 360, 358}, "");
        section({546, 444, 552, 358}, "");
        for (int i = 0; i < 2; ++i)
            button(
                {187 + i * 98, 444, 98, 28}, i ? "FILTER EG" : "AMP EG",
                [this, i] {
                    envelope = i;
                    pending = true;
                },
                envelope == i);
        for (int i = 0; i < 12; ++i)
            button(
                {383 + i * 59, 444, 59, 28},
                juce::String(i < 6 ? "V LFO " : "S LFO ") + juce::String(1 + i % 6),
                [this, i] {
                    lfo = i;
                    pending = true;
                },
                lfo == i);
        const int midi[]{ms_velocity,      ms_releasevelocity, ms_keytrack, ms_polyaftertouch,
                         ms_aftertouch,    ms_pitchbend,       ms_modwheel, ms_breath,
                         ms_expression,    ms_sustain,         ms_timbre,   ms_alternate_bipolar,
                         ms_random_bipolar};
        const char *names[]{"Velocity", "Release",   "Keytrack", "Poly AT", "Chan AT",
                            "Bend",     "Wheel",     "Breath",   "Expr",    "Sustain",
                            "Timbre",   "Alternate", "Random"};
        for (int j = 0; j < 13; ++j)
        {
            int m = midi[j];
            sourceButtons[m] =
                button({187 + j * 70, 472, 70, 23}, names[j], [this, m] { arm(m); }, armed == m);
            sourceButtons[m]->addMouseListener(this, false);
        }
        auto &e = s.adsr[envelope];
        auto &m = s.lfo[lfo];
        control({393, 495, 152, 22}, e.mode, "Mode");
        control({546, 495, 121, 22}, m.shape, "Shape");
        button(
            {668, 495, 182, 22},
            juce::String(lfo < 6 ? "LFO " : "SCENE LFO ") + juce::String(lfo % 6 + 1) +
                "   /   Assign",
            [this] { arm(ms_lfo1 + lfo); }, armed == ms_lfo1 + lfo);
        if (!timeline)
        {
            for (int j = 0; j < n_lfo_types; ++j)
            {
                auto b = button(
                    {547 + j % 5 * 22, 521 + j / 5 * 25, 22, 25}, lt_names[j],
                    [this, j] {
                        auto &shape =
                            engine.storage.getPatch().scene[editor.current_scene].lfo[lfo].shape;
                        for (auto &c : controls)
                            if (&c->target() == &shape)
                            {
                                c->graphValue(Parameter::intScaledToFloat(j, shape.val_max.i,
                                                                          shape.val_min.i));
                                pending = true;
                                break;
                            }
                    },
                    m.shape.val.i == j);
                static_cast<Button *>(b)->shape = j;
                b->setTooltip(lt_names[j]);
            }
            control({546, 579, 111, 32}, m.trigmode, "Trigger");
            control({546, 613, 111, 32}, m.unipolar, "Unipolar");
        }
        else
        {
            control({850, 495, 150, 22}, m.trigmode, "Trigger");
            control({1000, 495, 98, 22}, m.unipolar, "Unipolar");
        }
        row({187, 695, 284, 67}, {&e.a, &e.d, &e.s, &e.r});
        control({471, 695, 72, 67}, s.vca_velsense, "Vel gain");
        row({187, 763, 356, 32}, {&e.a_s, &e.d_s, &e.r_s});
        control({657, 670, 177, 22}, m.rate, "RATE");
        control({834, 670, 130, 22}, m.start_phase, "PHASE");
        control({964, 670, 134, 22}, m.attack, "EG ATT");
        row({546, 695, 390, 67}, {&m.rate, &m.start_phase, &m.deform, &m.magnitude});
        // Six envelope times share two narrow columns.
        Parameter *stages[]{&m.delay, &m.attack, &m.hold, &m.decay, &m.sustain, &m.release};
        const char *stageNames[]{"Del", "Att", "Hold", "Dec", "Sus", "Rel"};
        for (int j = 0; j < 6; ++j)
            control({936 + j % 2 * 81, 695 + j / 2 * 34, 81, 34}, *stages[j], stageNames[j]);
        section({1098, 444, 342, 118}, "TARGETS");
        button({1328, 444, 112, 24}, "Matrix  >", [this] {
            page = 3;
            pending = true;
        });
        section({1098, 562, 342, 240}, editor.current_scene ? "SCENE B    VOICING AND OUTPUT"
                                                            : "SCENE A    VOICING AND OUTPUT");
        row({1098, 586, 342, 24}, {&s.polymode, &s.keytrack_root});
        row({1098, 610, 342, 67}, {&s.octave, &s.pitch, &s.drift, &s.volume, &s.pan, &s.width});
        for (int i = 0; i < 4; ++i)
            control({1098 + (i % 2) * 171, 677 + i / 2 * 26, 171, 26}, s.send_level[i],
                    "Send " + juce::String(i + 1));
        control({1098, 730, 342, 28}, s.fm_switch, "FM routing");
        control({1098, 758, 342, 28}, s.fm_depth, "FM depth");
    }
    void mix(SurgeSceneStorage &s)
    {
        Parameter *inputs[][4] = {
            {&s.level_o1, &s.route_o1, &s.mute_o1, &s.solo_o1},
            {&s.level_o2, &s.route_o2, &s.mute_o2, &s.solo_o2},
            {&s.level_o3, &s.route_o3, &s.mute_o3, &s.solo_o3},
            {&s.level_ring_12, &s.route_ring_12, &s.mute_ring_12, &s.solo_ring_12},
            {&s.level_ring_23, &s.route_ring_23, &s.mute_ring_23, &s.solo_ring_23},
            {&s.level_noise, &s.route_noise, &s.mute_noise, &s.solo_noise}};
        const char *names[]{"OSC 1", "OSC 2", "OSC 3", "RING 1 x 2", "RING 2 x 3", "NOISE"};
        const char *roles[]{"Level", "Route", "Mute", "Solo"};
        for (int i = 0; i < 6; ++i)
        {
            int x = i * 240;
            section({x, 46, 240, 410}, names[i]);
            for (int j = 0; j < 4; ++j)
                control({x + 25, 181 + j * 68, 190, 66}, *inputs[i][j], roles[j]);
        }
        section({0, 456, 720, 344}, "FILTER PATH");
        row({10, 710, 700, 78}, {&s.fmInput[0], &s.fmInput[1], &s.oscillatorOff[0],
                                 &s.oscillatorOff[1], &s.oscillatorOff[2]});
        row({10, 506, 700, 88},
            {&s.level_pfg, &s.filterblock_configuration, &s.filter_balance, &s.feedback});
        row({10, 615, 700, 88},
            {&s.f2_cutoff_is_offset, &s.f2_link_resonance, &s.wsunit.type, &s.wsunit.drive});
        section({720, 456, 720, 344}, "SCENE OUTPUT");
        row({730, 506, 700, 88}, {&s.vca_level, &s.vca_velsense, &s.pan, &s.width, &s.volume});
        row({730, 615, 700, 88},
            {&s.send_level[0], &s.send_level[1], &s.send_level[2], &s.send_level[3]});
    }
    EffectPlot plots[6];
    std::array<int, 16> visibleSlots{};
    int slotAt(int row) const { return order[visibleSlots[row]]; }
    static constexpr int order[]{0, 1, 8, 9, 2, 3, 10, 11, 4, 5, 12, 13, 6, 7, 14, 15};
    void fx(SurgePatch &patch)
    {
        // Retain the selected slot, then show populated slots in signal order.
        std::iota(visibleSlots.begin(), visibleSlots.end(), 0);
        std::rotate(visibleSlots.begin(), visibleSlots.begin() + rack, visibleSlots.end());
        std::stable_partition(visibleSlots.begin() + 1, visibleSlots.end(),
                              [&](int i) { return patch.fx[order[i]].type.val.i != fxt_off; });
        const char *groups[]{"SCENE A INSERTS", "SCENE B INSERTS", "SENDS", "GLOBAL"};
        const char *prefix[]{"A", "B", "S", "G"};
        section({0, 46, 232, 756}, "SIGNAL PATH");
        control({111, 46, 121, 26}, patch.fx_bypass, "Bypass");
        for (int j = 0; j < 4; ++j)
        {
            section({0, 179 + j * 116, 232, 116}, groups[j]);
            for (int k = 0; k < 4; ++k)
            {
                int i = j * 4 + k;
                auto &slot = patch.fx[order[i]];
                auto id = juce::String(prefix[j]) + juce::String(k + 1);
                auto name = slot.type.val.i == fxt_off ? juce::String("Empty")
                                                       : juce::String(slot.type.get_display());
                auto b = button({1, 203 + j * 116 + k * 23, 230, 23}, name, [this, i] {
                    rack = i;
                    pending = true;
                });
                b->setTitle(id + "  " + name);
                static_cast<Button *>(b)->slot = id;
                b->setColour(juce::TextButton::buttonColourId, rack == i ? selection : panel);
                const bool used = slot.type.val.i != fxt_off;
                b->setColour(juce::TextButton::textColourOffId,
                             rack == i ? inkOn(selection).withAlpha(used ? 1.f : .7f)
                             : used    ? ink
                                       : muted);
                static_cast<Button *>(b)->row = true;
            }
        }
        auto &scene = patch.scene[editor.current_scene];
        section({0, 643, 232, 159},
                editor.current_scene ? "SEND LEVELS  /  SCENE B" : "SEND LEVELS  /  SCENE A");
        for (int j = 0; j < 4; ++j)
            control({1, 669 + j * 31, 230, 30}, scene.send_level[j], "Send " + juce::String(j + 1));
        for (int i = 0; i < 6; ++i)
        {
            int index = visibleSlots[i], y = 46 + i * 120;
            auto &slot = patch.fx[order[index]];
            section({232, y, 1208, 120},
                    juce::String(prefix[index / 4]) + juce::String(index % 4 + 1) + "   " +
                        (slot.type.val.i == fxt_off
                             ? juce::String("EMPTY")
                             : juce::String(slot.type.get_display()).toUpperCase()));
            control({233, y + 36, 168, 30}, slot.type, "Effect");
            if (slot.type.val.i == fxt_distortion || slot.type.val.i == fxt_conditioner)
                control({233, y + 77, 168, 27}, patch.effectMix[order[index]], "Mix");
            else if (slot.type.val.i != fxt_off)
                control({233, y + 77, 168, 27}, slot.return_level, "Return");
            int count = 0;
            for (int k = 0; k < n_fx_params; ++k)
                count += slot.p[k].ctrltype != ct_none;
            int col = 0;
            // Parameters use the plot column when the effect has no plot.
            if (plots[i].update(engine.storage, slot))
                ++geometry;
            const int left = plots[i].empty() ? 402 : 634, width = 1440 - left;
            for (int k = 0; k < n_fx_params; ++k)
            {
                if (slot.p[k].ctrltype == ct_none)
                    continue;
                int x = left + col * width / count;
                control({x, y + 25, left + (col + 1) * width / count - x, 89}, slot.p[k]);
                ++col;
            }
        }
        button({233, 767, 1206, 34}, "Next bank  >", [this] {
            rack = visibleSlots[6];
            pending = true;
        });
    }
    std::array<std::unique_ptr<Macro>, 8> macros;
    std::array<Reach, n_total_params> reach{};
    void updateRouting()
    {
        auto &patch = engine.storage.getPatch();
        int sc = editor.current_scene;
        auto &scene = patch.scene[sc];
        int wheelCount = 0;
        int selected = armed ? armed : ms_lfo1 + lfo;
        std::array<int, 3> ids{-1, -1, -1};
        std::array<float, 3> values{};
        int found = 0;
        std::array<int, 8> counts{};
        {
            // Don't compete with an audio-thread patch change or hold the lock while drawing.
            std::unique_lock lock(engine.storage.modRoutingMutex, std::try_to_lock);
            if (!lock)
                return;
            reach.fill({});
            auto add = [&](const auto &routes, int offset) {
                for (const auto &route : routes)
                {
                    int id = route.destination_id + offset;
                    if (route.muted || id < 0 || id >= n_total_params)
                        continue;
                    auto ms = modsources(route.source_id);
                    wheelCount += ms == ms_modwheel;
                    if (ms >= ms_ctrl1 && ms <= ms_ctrl8)
                        ++counts[ms - ms_ctrl1];
                    float depth = patch.param_ptr[id]->get_modulation_f01(route.depth);
                    if (page == 0 && ms == selected && found < 3)
                    {
                        ids[found] = id;
                        values[found++] = depth;
                    }
                    reach[id].add(depth, engine.isBipolarModulation(ms), ms == ms_keytrack);
                }
            };
            add(patch.modulation_global, 0);
            add(scene.modulation_scene, patch.scene_start[sc]);
            add(scene.modulation_voice, patch.scene_start[sc]);
            // Macros are global, so include their destinations in the other scene.
            for (auto *routes :
                 {&patch.scene[1 - sc].modulation_scene, &patch.scene[1 - sc].modulation_voice})
                for (const auto &r : *routes)
                    if (!r.muted && r.source_id >= ms_ctrl1 && r.source_id <= ms_ctrl8)
                        ++counts[r.source_id - ms_ctrl1];
        }
        if (page == 0)
        {
            bool changed = targetSource != selected || depths != values;
            targetSource = selected;
            depths = values;
            for (int i = 0; i < 3; ++i)
            {
                auto name = ids[i] < 0 ? juce::String()
                                       : juce::String(patch.param_ptr[ids[i]]->get_full_name());
                if (name != destinations[i])
                {
                    destinations[i] = name;
                    changed = true;
                }
            }
            if (changed)
                repaint(1098, 444, 342, 118);
        }
        if (!armed)
            wheel->setButtonText("Assign wheel   " + juce::String(wheelCount));
        for (int i = 0; i < 8; ++i)
            if (macros[i]->destinations != counts[i])
            {
                macros[i]->destinations = counts[i];
                macros[i]->repaint();
            }
        auto &f = scene.filterunit[0];
        auto &morph = scene.osc[0].p[0];
        auto &release = scene.adsr[0].r;
        keys.keyFollow({f.cutoff.get_value_f01(), morph.get_value_f01(), release.get_value_f01()},
                       {reach[f.cutoff.id].keytrack +
                            12.f * f.keytrack.val.f / (f.cutoff.val_max.f - f.cutoff.val_min.f),
                        reach[morph.id].keytrack, reach[release.id].keytrack},
                       scene.osc[0].type.val.i == ot_wavetable);
    }
    std::array<Surge::Widgets::OscillatorWaveformDisplay, 3> waves;
    std::array<Table, 3> tables;
    bool timeline{};
    std::map<std::uint32_t, double> starts;
    struct Curve
    {
        juce::Path path;
        std::vector<float> parameters;
        // Cycle phase at the left edge of an LFO plot.
        float phase{};
        // The LFO's own envelope shapes the first cycles only.
        bool shaped{};
    };
    std::array<Curve, 4> curves;
    // Each filter's response with its cutoff at mid-plot. The motion layer
    // slides this one, which has a slope to show on both sides of the cutoff.
    std::array<Curve, 2> responses;
    static constexpr float midCutoff = 6.2766f; // 632 Hz
    static std::vector<juce::Point<float>> plotResponse(const std::vector<float> &params,
                                                        float cutoff, juce::Path &path)
    {
        std::vector<juce::Point<float>> response;
        path.clear();
        if (params[0] == 0)
            return response;
        sst::filters::FilterPlotter plotter(12);
        sst::filters::FilterPlotParameters settings;
        settings.inputAmplitude *= std::exp2(params[4] / 18.f);
        auto data = plotter.plotFilterMagnitudeResponse(
            static_cast<sst::filters::FilterType>(int(params[0])),
            static_cast<sst::filters::FilterSubType>(int(params[1])), cutoff, params[3], settings);
        for (size_t k = 0; k < data.first.size(); ++k)
        {
            float hz = data.first[k], db = data.second[k];
            if (hz < 20 || hz > 20000 || !std::isfinite(db))
                continue;
            float x = 1100 + 338 * std::log10(hz / 20.f) / 3.f;
            float y = juce::jlimit(124.f, 280.f, 158.f - 2.5f * db);
            // Reach both plot edges: the plotter's bins do not land on them.
            if (response.empty())
                path.startNewSubPath(1100, y);
            path.lineTo(x, y);
            response.emplace_back(69.f + 12.f * std::log2(hz / 440.f), db);
        }
        if (!response.empty())
            path.lineTo(1438, path.getCurrentPosition().y);
        return response;
    }
    // The WCLAP page composites live indicators over the worker canvas. Only
    // ship geometry when the patch, projection or selected view changes.
    bool composite{};
    unsigned geometry{};
#if defined(__EMSCRIPTEN__)
    std::vector<unsigned> sentView;
    void publishView()
    {
        const bool visible = isVisible() && !editor.isAnyOverlayOpenAtAll();
        std::vector<unsigned> view{unsigned(visible),
                                   unsigned(page),
                                   unsigned(editor.current_scene),
                                   unsigned(filter),
                                   unsigned(envelope),
                                   unsigned(lfo),
                                   unsigned(timeline),
                                   geometry};
        for (auto &t : tables)
        {
            view.push_back(t.version());
            view.push_back(t.view());
            view.push_back(unsigned(juce::roundToInt(t.position() * 1e6f)));
        }
        if (view == sentView)
            return;
        sentView = view;
        const auto &eg = engine.storage.getPatch().scene[editor.current_scene].adsr[envelope];
        // clang-format off
        EM_ASM({
            globalThis.vectorView =( { visible: !!$0, page: $1, scene: $2, filter: $3, envelope: $4,
                lfo: $5, timeline: !!$6, attack: $7, decay: $8, release: $9, curves: [], tables: [], fx: [] } );
        }, visible, page, editor.current_scene, filter, envelope, lfo, timeline,
            std::exp2(eg.a.val.f), std::exp2(eg.d.val.f), std::exp2(eg.r.val.f));
        // clang-format on
        auto sendPath = [](int slot, int line, const juce::Path &path, float value,
                           float dial = 0.f, float phase = 0.f, bool shaped = false,
                           float base = 0.f) {
            std::vector<float> points;
            juce::PathFlatteningIterator it(path);
            while (it.next())
            {
                if (points.empty())
                    points.insert(points.end(), {it.x1, it.y1});
                points.insert(points.end(), {it.x2, it.y2});
            }
            // clang-format off
            EM_ASM({
                const points = HEAPF32.slice($2 >> 2, ($2 >> 2) + $3);
                const v = globalThis.vectorView;
                if ($1 < 0) v.curves[$0] = ({points, cutoff: $4, dial: $5, phase: $6, shaped: !!$7, base: $8});
                else {
                    if (!v.fx[$0]) v.fx[$0] = ({lines: [], seconds: $4});
                    v.fx[$0].lines.push(points);
                }
            }, slot, line, points.data(), points.size(), value, dial, phase, shaped, base);
            // clang-format on
        };
        if (visible && page == 0)
        {
            for (int i = 0; i < 4; ++i)
                sendPath(i, -1, i < 2 ? responses[i].path : curves[i].path, i < 2 ? midCutoff : 0.f,
                         i < 2 ? engine.storage.getPatch()
                                     .scene[editor.current_scene]
                                     .filterunit[i]
                                     .cutoff.get_value_f01()
                               : 0.f,
                         curves[i].phase, curves[i].shaped,
                         i < 2 && curves[i].parameters.size() > 2 ? curves[i].parameters[2] : 0.f);
            for (int i = 0; i < 3; ++i)
            {
                auto &t = tables[i];
                if (!t.view() || !t.frames())
                    continue;
                // clang-format off
                EM_ASM({
                    globalThis.vectorView.tables[$0] = ({mode:$1, count:$2, total:$3, steps:$4, position:$6,
                        samples:HEAPF32.slice($5 >> 2, ($5 >> 2) + $2 * $4)});
                }, i, t.view(), t.frames(), t.frameCount(), t.resolution(), t.overview(), t.position());
                // clang-format on
            }
        }
        if (visible && page == 2)
            for (int i = 0; i < 6; ++i)
                if (plots[i].sweepSeconds())
                    for (int j = 0; j < 4; ++j)
                        if (!plots[i].tracePath(j).isEmpty())
                            sendPath(i, j, plots[i].tracePath(j), plots[i].sweepSeconds());
        EM_ASM({ postMessage({vectorView : globalThis.vectorView}); });
    }
#endif
    void updateCurves()
    {
        auto &patch = engine.storage.getPatch();
        const int sc = editor.current_scene;
        auto &s = patch.scene[sc];
        for (int i = 0; i < 2; ++i)
        {
            auto &f = s.filterunit[i];
            auto &curve = curves[i];
            float cutoff = f.cutoff.val.f;
            if (i && s.f2_cutoff_is_offset.val.b)
                cutoff += s.filterunit[0].cutoff.val.f;
            float res = i && s.f2_link_resonance.val.b ? s.filterunit[0].resonance.val.f
                                                       : f.resonance.val.f;
            std::vector<float> params{float(f.type.val.i), float(f.subtype.val.i), cutoff, res,
                                      s.level_pfg.val.f};
            if (params == curve.parameters)
                continue;
            curve.parameters = std::move(params);
            ++geometry;
            const auto response = plotResponse(curve.parameters, cutoff, curve.path);
            auto shape = curve.parameters;
            shape[2] = midCutoff;
            if (shape != responses[i].parameters)
            {
                plotResponse(shape, midCutoff, responses[i].path);
                responses[i].parameters = std::move(shape);
            }
            keys.setResponse(i, cutoff, response);
            repaint(1099, 122, 340, 160);
        }
        if (page != 0)
            return;
        auto &eg = s.adsr[envelope];
        auto &lf = s.lfo[lfo];
        for (int i = 0; i < 2; ++i)
        {
            auto &curve = curves[2 + i];
            std::vector<float> values{float(sc), float(i ? lfo : envelope),
                                      float(engine.storage.samplerate),
                                      engine.storage.temposyncratio};
            values.push_back(float(timeline));
            pdata local[n_scene_params]{};
            auto copy = [&](Parameter &p) {
                local[p.param_id_in_scene] = p.val;
                values.push_back(p.get_value_f01());
                values.push_back(p.temposync ? 1.f : 0.f);
            };
            if (i)
                for (auto *p : {&lf.rate, &lf.shape, &lf.start_phase, &lf.magnitude, &lf.deform,
                                &lf.trigmode, &lf.unipolar, &lf.delay, &lf.hold, &lf.attack,
                                &lf.decay, &lf.sustain, &lf.release})
                    copy(*p);
            else
                for (auto *p : {&eg.a, &eg.d, &eg.s, &eg.r, &eg.a_s, &eg.d_s, &eg.r_s, &eg.mode,
                                &eg.slope[0], &eg.slope[1], &eg.slope[2]})
                    copy(*p);
            if (values == curve.parameters)
                continue;
            curve.parameters = std::move(values);
            ++geometry;
            curve.path.clear();
            ADSRModulationSource adsr;
            std::unique_ptr<LFOModulationSource> source;
            curve.shaped = i && (lf.delay.val.f > lf.delay.val_min.f ||
                                 lf.attack.val.f > lf.attack.val_min.f ||
                                 lf.sustain.val.f < lf.sustain.val_max.f);
            float rate = engine.storage.samplerate / BLOCK_SIZE;
            float gate = std::exp2(eg.a.val.f) + std::exp2(eg.d.val.f) + .35f;
            float duration = gate + std::exp2(eg.r.val.f);
            if (i)
            {
                source = std::make_unique<LFOModulationSource>();
                local[lf.trigmode.param_id_in_scene].i = lm_keytrigger;
                source->assign(&engine.storage, &lf, local, nullptr, &patch.stepsequences[sc][lfo],
                               &patch.msegs[sc][lfo], &patch.formulamods[sc][lfo], true);
                source->setIsVoice(lfo < n_lfos_voice);
                Surge::Formula::setupEvaluatorStateFrom(source->formulastate, patch, sc);
                source->attack();
                duration =
                    3.f /
                    std::max(.01f, std::exp2(lf.rate.val.f) *
                                       (lf.rate.temposync ? engine.storage.temposyncratio : 1.f));
            }
            else
            {
                adsr.init(&engine.storage, &eg, local, nullptr);
                adsr.attack();
            }
            if (timeline)
            {
                gate = 1.4f;
                duration = 2.f;
            }
            const int blocks = juce::jlimit(1, 12000, int(rate * duration));
            for (int j = 0; j <= blocks; ++j)
            {
                float v;
                if (i)
                {
                    if (timeline && j == int(rate * gate))
                        source->release();
                    source->process_block();
                    if (!j)
                        curve.phase = source->getPhase();
                    v = source->get_output(0) * .5f + .5f;
                }
                else
                {
                    if (j == int(rate * gate))
                        adsr.release();
                    adsr.process_block();
                    v = adsr.get_output(0);
                }
                if (!std::isfinite(v))
                    continue;
                float x = (i ? 661.f : 189.f) + (i ? 432.f : 351.f) * j / blocks;
                float y = 662.f - juce::jlimit(0.f, 1.f, v) * 138.f;
                if (timeline)
                {
                    x = 189.f + 903.f * j / blocks;
                    y = (i ? 631.f : 573.f) - juce::jlimit(0.f, 1.f, v) * 52.f;
                }
                if (j == 0)
                    curve.path.startNewSubPath(x, y);
                else
                    curve.path.lineTo(x, y);
            }
            repaint(185, 470, 913, 206);
        }
    }
    int matrixPage{}, sourcePage{};
    static constexpr int rows = 28;
    int armed{}, pinnedTarget{-1}, pinnedSource{};
    juce::TextButton *wheel{};
    void arm(int m)
    {
        armed = armed == m ? 0 : m;
        status = armed ? "Click a control to select a modulation target" : "";
        pending = true;
    }
    bool assign(Parameter &p)
    {
        if (!armed)
            return false;
        if (!engine.isValidModulation(p.id, modsources(armed)))
        {
            status = "Unavailable for this source. Select another target.";
            repaint(0, 902, 980, 22);
            return true;
        }
        // A zero-depth route has no engine entry. Keep its cell in view until edited.
        pinnedTarget = p.id;
        pinnedSource = armed;
        sourcePage = (armed - ms_velocity) / rows;
        armed = matrixPage = 0;
        page = 3;
        pending = true;
        status = juce::String(p.get_full_name()) + " selected. Drag the highlighted depth.";
        return true;
    }
    std::array<int, n_modsources> outputs{};
    bool routedOnly{};
    std::array<juce::TextButton *, n_modsources> sourceButtons{};
    void refreshSources()
    {
        for (int m = ms_velocity; m < n_modsources; ++m)
        {
            if (!sourceButtons[m])
                continue;
            auto ms = modsources(m);
            auto sc = editor.current_scene;
            int count = 0;
            for (const auto &route : engine.getModulationsFromSource(sc, ms))
                count += route.second == outputs[m];
            auto label = juce::String(ModulatorName::modulatorName(&engine.storage, ms, false, sc));
            if (engine.getMaxModulationIndex(sc, ms) > 1)
                label += " / " + juce::String(outputs[m] + 1);
            auto *b = static_cast<Button *>(sourceButtons[m]);
            const auto detail = count ? juce::String(count) : juce::String();
            if (b->detail != detail)
            {
                b->detail = detail;
                b->repaint();
            }
            b->setButtonText(label);
        }
    }
    std::vector<std::unique_ptr<juce::Slider>> cells;
    void matrix()
    {
        section({0, 46, 1440, 754}, "MODULATION MATRIX");
        button({1140, 46, 140, 26}, "Routing list",
               [this] { editor.showOverlay(SurgeGUIEditor::MODULATION_EDITOR); });
        constexpr int perPage = 10;

        int first = ms_velocity + rows * sourcePage;
        int end = std::min(first + rows, int(n_modsources));
        button({2, 78, 185, 32}, sourcePage ? "Earlier sources" : "More sources", [this] {
            sourcePage = 1 - sourcePage;
            pending = true;
        });
        button(
            {2, 111, 185, 32}, routedOnly ? "Show all targets" : "Show routed targets",
            [this] {
                routedOnly = !routedOnly;
                matrixPage = 0;
                pending = true;
            },
            routedOnly);
        for (int m = first; m < end; ++m)
        {
            auto maxOut = engine.getMaxModulationIndex(editor.current_scene, modsources(m));
            outputs[m] %= maxOut;
            sourceButtons[m] = button(
                {2, 174 + (m - first) * 22, maxOut > 1 ? 158 : 185, 22}, "Source",
                [this, m] { arm(m); }, armed == m);
            static_cast<Button *>(sourceButtons[m])->row = true;
            sourceButtons[m]->addMouseListener(this, false);
            if (maxOut > 1)
                button({160, 174 + (m - first) * 22, 27, 22}, ">", [this, m, maxOut] {
                    outputs[m] = (outputs[m] + 1) % maxOut;
                    pending = true;
                });
            sourceButtons[m]->setTitle(ModulatorName::modulatorName(&engine.storage, modsources(m),
                                                                    false, editor.current_scene));
        }
        refreshSources();
        auto &patch = engine.storage.getPatch();
        std::vector<Parameter *> targets;
        for (auto *p : patch.param_ptr)
            if (p->ctrltype != ct_none && (!p->scene || p->scene == editor.current_scene + 1) &&
                (!routedOnly || p->id == pinnedTarget || engine.isModDestUsed(p->id)) &&
                (p->id == pinnedTarget || engine.isValidModulation(p->id, ms_slfo1) ||
                 engine.isValidModulation(p->id, ms_velocity)))
                targets.push_back(p);
        auto &scn = patch.scene[editor.current_scene];
        size_t priority = 0;
        for (Parameter *p : {&scn.filterunit[0].cutoff, &scn.osc[0].p[0], &scn.pitch, &scn.width,
                             &scn.filterunit[1].cutoff, &scn.wsunit.drive, &scn.adsr[0].d,
                             &scn.adsr[0].r, &scn.pan, &scn.volume})
        {
            auto it = std::find(targets.begin() + priority, targets.end(), p);
            if (it != targets.end())
            {
                std::rotate(targets.begin() + priority, it, it + 1);
                ++priority;
            }
        }
        auto selected = std::find_if(targets.begin(), targets.end(),
                                     [this](auto *p) { return p->id == pinnedTarget; });
        if (selected != targets.end())
            std::rotate(targets.begin(), selected, selected + 1);
        int last = std::max(0, (int(targets.size()) - 1) / perPage);
        matrixPage = std::min(matrixPage, last);
        button({1280, 46, 75, 26}, "Previous", [this] {
            matrixPage = std::max(0, matrixPage - 1);
            pending = true;
        });
        button({1355, 46, 84, 26}, "Next", [this, last] {
            matrixPage = std::min(last, matrixPage + 1);
            pending = true;
        });
        for (int col = 0; col < perPage && matrixPage * perPage + col < int(targets.size()); ++col)
        {
            auto *p = targets[matrixPage * perPage + col];
            int x = 190 + 125 * col;
            // Two filters and three oscillators share parameter names.
            auto name = juce::String(p->get_full_name());
            if (p->scene && (name.startsWith("A ") || name.startsWith("B ")))
                name = name.substring(2);
            control({x, 75, 124, 73}, *p, name);
            for (int j = 0; j < end - first; ++j)
            {
                auto ms = modsources(first + j);
                int output = outputs[first + j];
                if (!engine.isValidModulation(p->id, ms))
                    continue;
                auto &cell = *cells.emplace_back(std::make_unique<juce::Slider>());
                // The panel draws the grid. Outline only the cell just assigned.
                cell.setColour(juce::Slider::textBoxOutlineColourId,
                               p->id == pinnedTarget && ms == pinnedSource
                                   ? yellow
                                   : juce::Colours::transparentBlack);
                cell.setSliderStyle(juce::Slider::LinearBar);
                cell.setRange(-1, 1, .001);
                cell.setColour(juce::Slider::trackColourId, juce::Colours::transparentBlack);
                cell.setColour(juce::Slider::textBoxBackgroundColourId,
                               juce::Colours::transparentBlack);
                cell.setColour(juce::Slider::textBoxTextColourId, mintText);
                cell.textFromValueFunction = [](double v) {
                    return std::abs(v) < .0005 ? juce::String() : juce::String(v * 100, 1) + " %";
                };
                cell.valueFromTextFunction = [](const juce::String &v) {
                    return v.getDoubleValue() / (v.containsChar('%') ? 100. : 1.);
                };
                cell.setTextBoxStyle(juce::Slider::TextBoxLeft, false, 65, 21);
                cell.setDoubleClickReturnValue(true, 0);
                int sc = editor.current_scene;
                cell.setTitle(
                    juce::String(ModulatorName::modulatorName(&engine.storage, ms, false, sc)) +
                    " to " + p->get_full_name());
                cell.setValue(engine.getModDepth01(p->id, ms, sc, output),
                              juce::dontSendNotification);
                // Setting an unrouted cell's zero does not refresh its default text.
                cell.updateText();
                auto remember = [this, p, ms, sc, output] {
                    editor.undoManager()->pushModulationChange(
                        p->id, p, ms, sc, output, engine.getModDepth01(p->id, ms, sc, output),
                        engine.isModulationMuted(p->id, ms, sc, output));
                };
                cell.onDragStart = remember;
                cell.onValueChange = [this, p, ms, sc, output, &cell, remember] {
                    if (!cell.isMouseButtonDown())
                        remember();
                    engine.setModDepth01(p->id, ms, sc, output, float(cell.getValue()));
                    refreshSources();
                    repaint(cell.getBounds());
                };
                cell.setBounds(x, 174 + j * 22, 99, 20);
                for (auto *child : cell.getChildren())
                    if (auto *label = dynamic_cast<juce::Label *>(child))
                        label->setFont(inter());
                bool off = engine.isModulationMuted(p->id, ms, sc, output);
                auto *mute = button(
                    {x + 99, 173 + j * 22, 25, 22}, "M",
                    [this, p, ms, sc, output, remember] {
                        if (!engine.isActiveModulation(p->id, ms, sc, output))
                            return;
                        remember();
                        engine.muteModulation(p->id, ms, sc, output,
                                              !engine.isModulationMuted(p->id, ms, sc, output));
                        engine.storage.getPatch().isDirty = true;
                        pending = true;
                    },
                    off);
                static_cast<Button *>(mute)->hideWhenIdle = !off;
                mute->setTitle("Mute " + cell.getTitle());
                addAndMakeVisible(cell);
            }
        }
    }
    Control *horizontal{}, *vertical{};
    float initialX{}, initialY{};
    bool mappingGesture{};
    std::unique_ptr<Control> cutoffControl;
    int mappedFilter{};
    void mapKey(int x)
    {
        if (!horizontal)
            return;
        int n = keys.nearestKey(x - keys.getX());
        if (cutoffControl)
        {
            auto &s = engine.storage.getPatch().scene[editor.current_scene];
            float semitones = n - 69.f;
            if (mappedFilter && s.f2_cutoff_is_offset.val.b)
                semitones -= s.filterunit[0].cutoff.val.f;
            auto &p = horizontal->target();
            horizontal->graphValue((semitones - p.val_min.f) / (p.val_max.f - p.val_min.f));
        }
        else
            horizontal->graphValue(Parameter::intScaledToFloat(n, 127, 0));
    }
    void endGesture()
    {
        if (horizontal)
            horizontal->endGraphEdit();
        if (vertical)
            vertical->endGraphEdit();
        horizontal = vertical = nullptr;
        cutoffControl.reset();
        mappingGesture = false;
    }
    void mouseDown(const juce::MouseEvent &event) override
    {
        if (!event.mods.isLeftButtonDown() || event.mods.isPopupMenu())
            return;
        auto pos = event.getEventRelativeTo(this).getPosition();
        auto &s = engine.storage.getPatch().scene[editor.current_scene];
        auto match = [&](Parameter &p) -> Control * {
            for (auto &c : controls)
                if (&c->target() == &p)
                    return c.get();
            return nullptr;
        };
        endGesture();
        if ((keys.mapping() || keys.filters()) && keys.getBounds().contains(pos))
        {
            mappingGesture = true;
            bool top = pos.y < keys.getY() + 34;
            if (keys.filters())
            {
                // Route either flag through normal undo and host automation even on Mix/FX.
                mappedFilter = top ? 0 : 1;
                cutoffControl = std::make_unique<Control>(
                    editor, s.filterunit[mappedFilter].cutoff, "Cutoff", [this](Parameter &p) {
                        status = juce::String(p.get_full_name()) + "   " + p.get_display();
                        repaint(0, 902, 980, 22);
                    });
                horizontal = cutoffControl.get();
            }
            else
                horizontal = match(top ? engine.storage.getPatch().splitpoint : s.keytrack_root);
            if (horizontal)
                horizontal->beginGraphEdit();
            mapKey(pos.x);
            return;
        }
        if (page)
            return;
        if (Rect{1099, 122, 340, 160}.contains(pos))
        {
            horizontal = match(s.filterunit[filter].cutoff);
            vertical = match(s.filterunit[filter].resonance);
        }
        else if (!timeline && Rect{187, 518, 357, 151}.contains(pos))
        {
            auto &e = s.adsr[envelope];
            auto a = std::exp2(e.a.val.f), d = std::exp2(e.d.val.f), r = std::exp2(e.r.val.f);
            auto t = (pos.x - 189) / 351.f * (a + d + .35f + r);
            if (t < a + d * .5f)
                horizontal = match(e.a);
            else if (t < a + d + .175f)
            {
                horizontal = match(e.d);
                vertical = match(e.s);
            }
            else
                horizontal = match(e.r);
        }
        else
            for (int i = 0; i < 3; ++i)
                if (waves[i].getBounds().reduced(0, 22).contains(pos) &&
                    s.osc[i].type.val.i == ot_wavetable)
                    vertical = match(s.osc[i].p[0]);
        if (horizontal)
        {
            initialX = horizontal->getValue();
            horizontal->beginGraphEdit();
        }
        if (vertical)
        {
            initialY = vertical->getValue();
            vertical->beginGraphEdit();
        }
    }
    void mouseDrag(const juce::MouseEvent &event) override
    {
        if (mappingGesture)
            return mapKey(event.getEventRelativeTo(this).x);
        const float scale = event.mods.isShiftDown() ? .1f : 1.f;
        if (horizontal)
            horizontal->graphValue(initialX + scale * event.getDistanceFromDragStartX() / 330.f);
        if (vertical)
            vertical->graphValue(initialY - scale * event.getDistanceFromDragStartY() / 150.f);
    }
    void mouseUp(const juce::MouseEvent &event) override
    {
        endGesture();
        if (!event.mouseWasDraggedSinceMouseDown())
            return;
        int source = event.originalComponent == wheel ? int(ms_modwheel) : 0;
        for (int m = ms_velocity; m < n_modsources; ++m)
            if (event.originalComponent == sourceButtons[m])
                source = m;
        if (source)
            for (auto &c : controls)
                if (c->getBounds().contains(event.getEventRelativeTo(this).getPosition()))
                {
                    armed = source;
                    assign(c->target());
                    pending = true;
                    return;
                }
    }
    void rebuild()
    {
        endGesture();
        pending = false;
        sourceButtons.fill(nullptr);
        buttons.clear();
        controls.clear();
        cells.clear();
        sections.clear();
        for (auto &m : macros)
            m->setVisible(false);
        for (auto &table : tables)
            table.setVisible(false);
        for (auto &wave : waves)
            wave.setVisible(false);
        auto &p = engine.storage.getPatch();
        int sc = builtScene = editor.current_scene;
        auto &s = p.scene[sc];
        const char *tabs[]{"Osc", "Mix", "FX", "Matrix", "Global"};
        for (int i = 0; i < 5; ++i)
            static_cast<Button *>(button(
                                      {108 + i * 57, 4, 57, 36}, tabs[i],
                                      [this, i] {
                                          page = i;
                                          pending = true;
                                      },
                                      page == i))
                ->tab = true;
        patchButton =
            button({430, 2, 193, 22}, p.name, [this] { editor.patchSelector->showClassicMenu(); });
        button({623, 2, 26, 22}, "<", [this] { editor.loadPatchWithDirtyCheck(false, false); });
        button({649, 2, 26, 22}, ">", [this] { editor.loadPatchWithDirtyCheck(true, false); });
        auto icon = [this](Rect r, const char *title, const char *symbol, auto action) {
            auto b = button(r, title, action);
            b->setButtonText(juce::String::fromUTF8(symbol));
            b->setTooltip(title);
        };
        icon({402, 2, 28, 22}, "Save", "▣",
             [this] { editor.showOverlay(SurgeGUIEditor::SAVE_PATCH); });
        icon({680, 6, 29, 30}, "Undo", "↶", [this] { editor.undoManager()->undo(); });
        icon({710, 6, 29, 30}, "Redo", "↷", [this] { editor.undoManager()->redo(); });
        for (int i = 0; i < 2; ++i)
        {
            auto b = button(
                {1048 + i * 22, 11, 22, 22}, i ? "Scene B" : "Scene A",
                [this, i] { editor.changeSelectedScene(i); }, sc == i);
            b->setButtonText(i ? "B" : "A");
        }
        control({1095, 9, 78, 26}, p.scenemode, "Type");
        control({1175, 9, 97, 26}, p.polylimit, "POLY");
        control({1275, 4, 90, 36}, p.volume, "MAIN");
        icon({1410, 6, 26, 32}, "More", "⋮", [this] { editor.showVectorControls(false); });
        switch (page)
        {
        case 0:
            osc(s);
            for (int i = 0; i < 3; ++i)
            {
                auto &w = waves[i];
                w.setFlat();
                w.setBounds(95 + i * 303, 116, 300, 170);
                w.setSkin(editor.currentSkin, editor.bitmapStore);
                w.setStorage(&engine.storage);
                w.setOscStorage(&s.osc[i]);
                w.setSurgeGUIEditor(&editor);
                w.onOscillatorTypeChanged();
                w.setTitle("Oscillator " + juce::String(i + 1) + " waveform");
                w.setVisible(true);
                auto &table = tables[i];
                addChildComponent(table);
                table.setBounds(w.getBounds());
                table.attach(w);
            }
            break;
        case 1:
            mix(s);
            break;
        case 2:
            fx(p);
            break;
        case 3:
            matrix();
            break;
        case 4:
        {
            section({0, 46, 720, 377}, "VOICE AND TUNING");
            row({0, 117, 720, 92}, {&p.character, &p.scenemode, &p.splitpoint, &p.polylimit});
            row({0, 262, 720, 92}, {&s.polymode, &s.pbrange_dn, &s.pbrange_up, &s.keytrack_root});
            section({720, 46, 720, 377}, "VECTOR ENGINE");
            row({720, 117, 720, 92},
                {&p.inputTranspose, &p.chordLatch, &s.sceneLimit, &s.waveBias});
            row({720, 262, 720, 92},
                {&s.oscillatorOff[0], &s.oscillatorOff[1], &s.oscillatorOff[2], &s.drift});
            section({0, 423, 720, 377}, "MODULATION");
            auto &amp = s.adsr[0].slope;
            auto &flt = s.adsr[1].slope;
            row({0, 494, 720, 92}, {&s.fmInput[0], &s.fmInput[1], &amp[0], &amp[1]});
            row({0, 639, 720, 92}, {&amp[2], &flt[0], &flt[1], &flt[2]});
            section({720, 423, 720, 377}, "EFFECT SECTIONS");
            row({720, 494, 720, 92}, {&p.sectionBypass[0], &p.sectionBypass[1], &p.sectionBypass[2],
                                      &p.sectionBypass[3]});
            row({720, 639, 720, 92}, {&s.send_level[0], &s.send_level[1], &p.fx_bypass, &p.volume});
            int overlayX = 0;
            for (auto entry :
                 std::initializer_list<std::pair<const char *, SurgeGUIEditor::OverlayTags>>{
                     {"Tuning", SurgeGUIEditor::TUNING_EDITOR},
                     {"Formula", SurgeGUIEditor::FORMULA_EDITOR},
                     {"Wavetable script", SurgeGUIEditor::WTS_EDITOR},
                     {"MSEG", SurgeGUIEditor::MSEG_EDITOR},
                     {"Oscilloscope", SurgeGUIEditor::OSCILLOSCOPE},
                     {"Shortcuts", SurgeGUIEditor::KEYBINDINGS_EDITOR}})
                button({(overlayX += 240) - 240, 764, 240, 35}, entry.first,
                       [this, entry] { editor.showOverlay(entry.second); });
            break;
        }
        }
        wheel = button(
            {2, 902, 153, 22},
            armed ? juce::String("Cancel ") +
                        ModulatorName::modulatorName(&engine.storage, modsources(armed), false, sc)
                  : juce::String("Assign wheel"),
            [this] { arm(armed ? armed : int(ms_modwheel)); }, armed != 0);
        wheel->addMouseListener(this, false);
        if (page == 0)
            button(
                {156, 902, 110, 22}, "Timeline",
                [this] {
                    timeline = !timeline;
                    pending = true;
                },
                timeline);
        control({44, 818, 69, 25}, s.pbrange_up, "+");
        control({44, 844, 69, 25}, s.pbrange_dn, "-");
        button({186, 803, 92, 28}, "Tuning",
               [this] { editor.showOverlay(SurgeGUIEditor::TUNING_EDITOR); });
        button({278, 803, 79, 28}, "Scope",
               [this] { editor.showOverlay(SurgeGUIEditor::OSCILLOSCOPE); });
        control({357, 803, 123, 28}, p.splitpoint, "Split");
        control({480, 803, 147, 28}, s.keytrack_root, "Keytrack");
        button(
            {628, 803, 85, 28}, "Sustain",
            [this] {
                sustain = !sustain;
                using Event = SurgeSynthProcessor::midiR;
                editor.juceEditor->processor.midiFromGUI.push(
                    Event(Event::SUSPEDAL, sustain ? 127 : 0));
                pending = true;
            },
            sustain);
        button({988, 803, 110, 28}, "Keys", [this] { keys.menu(); });
        control({1099, 803, 167, 28}, s.polymode, "Mode");
        control({1266, 803, 172, 28}, s.keytrack_root, "Keytrack");
        control({1189, 832, 91, 68}, s.portamento, "Porta");
        repaint();
    }

  public:
    Panel(SurgeGUIEditor &e, SurgeSynthesizer &s)
        : editor(e), engine(s), keys(e.juceEditor->processor.midiKeyboardState, s.storage)
    {
        setOpaque(true);
#if defined(__EMSCRIPTEN__)
        composite = EM_ASM_INT({ return !!globalThis.SurgeWorkerCanvas; });
#endif
        setFocusContainerType(juce::Component::FocusContainerType::keyboardFocusContainer);
        for (int i = 0; i < 8; ++i)
        {
            macros[i] = std::make_unique<Macro>();
            auto &m = *macros[i];
            m.setTitle("Macro " + juce::String(i + 1));
            m.setSliderStyle(juce::Slider::RotaryVerticalDrag);
            m.setRange(0, 1, .001);
            m.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
            m.onDragStart = [this, i] { editor.juceEditor->beginMacroEdit(i); };
            m.onDragEnd = [this, i] { editor.juceEditor->endMacroEdit(i); };
            m.onValueChange = [this, i] {
                editor.juceEditor->processor.macrosById[i]->setValueNotifyingHost(
                    float(macros[i]->getValue()));
            };
            addChildComponent(m);
        }
        for (auto &wave : waves)
        {
            addChildComponent(wave);
            wave.addMouseListener(this, true);
        }
        recolour();
        keys.setBounds(186, 833, Keys::stripWidth, 68);
        using Event = SurgeSynthProcessor::midiR;
        for (auto *w : {&pitchWheel, &modWheel})
        {
            bool pitch = w == &pitchWheel;
            w->setTitle(pitch ? "Pitch wheel" : "Modulation wheel");
            w->setSliderStyle(juce::Slider::LinearVertical);
            w->setRange(pitch ? -8192 : 0, pitch ? 8191 : 127, 1);
            w->setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
            w->setBounds(pitch ? 6 : 115, 810, 36, 70);
            w->onValueChange = [this, w, pitch] {
                editor.juceEditor->processor.midiFromGUI.push(
                    Event(pitch ? Event::PITCHWHEEL : Event::MODWHEEL, int(w->getValue())));
            };
            addAndMakeVisible(w);
        }
        pitchWheel.onDragEnd = [this] { pitchWheel.setValue(0, juce::sendNotificationSync); };
        addAndMakeVisible(keys);
    }
    ~Panel() override
    {
        for (auto &wave : waves)
            wave.removeMouseListener(this);
        endGesture();
    }
    // The palette changed. Buttons and cells hold their colors, so build them
    // again; everything else reads the palette as it paints.
    void recolour()
    {
        for (auto &m : macros)
            m->setColour(juce::Slider::rotarySliderFillColourId, yellow);
        keys.setColour(juce::MidiKeyboardComponent::whiteNoteColourId, raised);
        keys.setColour(juce::MidiKeyboardComponent::blackNoteColourId, black);
        keys.setColour(juce::MidiKeyboardComponent::keyDownOverlayColourId, yellow);
        keys.setColour(juce::MidiKeyboardComponent::textLabelColourId, ink);
        for (auto &table : tables)
            table.recolour();
        pending = true;
    }
    void reset()
    {
        armed = 0;
        pinnedTarget = -1;
        sources.invalidate();
        for (auto &curve : curves)
            curve.parameters.clear();
        pending = true;
    }
    juce::String shownPatchLine;
    int builtScene{-1};
    juce::String patchLine() const
    {
        const auto &patch = engine.storage.getPatch();
        return juce::String(patch.category) + "   /   " + juce::String(patch.author) +
               (patch.isDirty ? "   /   Modified" : "");
    }
    void tick()
    {
        keys.updateAudio(isVisible(), editor.isAnyOverlayPresent(SurgeGUIEditor::OSCILLOSCOPE),
                         composite && page == 1);
#if defined(__EMSCRIPTEN__)
        if (composite && !isVisible())
            publishView();
#endif
        if (!isVisible())
            return;
        auto &mappingPatch = engine.storage.getPatch();
        keys.mappingValues(mappingPatch.splitpoint.val.i,
                           mappingPatch.scene[editor.current_scene].keytrack_root.val.i);
        keys.setTrackColour(editor.juceEditor->processor.vectorTrackColour);
        // Never paint one scene's plots between the other's controls.
        if (pending || !patchButton || builtScene != editor.current_scene)
            rebuild();

        if (auto line = patchLine(); line != shownPatchLine)
        {
            shownPatchLine = line;
            repaint(402, 24, 272, 17);
        }
        if (patchButton->getButtonText() != juce::String(engine.storage.getPatch().name))
            patchButton->setButtonText(engine.storage.getPatch().name);
        updateRouting();
        if (page == 0)
        {
            const auto &s = mappingPatch.scene[editor.current_scene];
            const bool solos[]{s.solo_o1.val.b, s.solo_o2.val.b, s.solo_o3.val.b};
            const bool mutes[]{s.mute_o1.val.b, s.mute_o2.val.b, s.mute_o3.val.b};
            const bool solo = solos[0] || solos[1] || solos[2] || s.solo_ring_12.val.b ||
                              s.solo_ring_23.val.b || s.solo_noise.val.b;
            for (int i = 0; i < 3; ++i)
                if (const bool muted = solo ? !solos[i] : mutes[i]; waves[i].isMuted != muted)
                {
                    waves[i].isMuted = muted;
                    waves[i].repaint();
                }
        }
        if (page <= 1 && sources.update(engine.storage, editor.current_scene, waves))
        {
            if (page == 1)
                repaint(0, 70, 1440, 730);
            else
            {
                repaint(94, 116, 909, 170);
                repaint(0, 70, 94, 262);
                repaint(1004, 70, 94, 86);
            }
        }
        for (auto &c : controls)
            c->refresh(reach[c->target().id]);
        for (int i = 0; i < 8; ++i)
            if (!macros[i]->isMouseButtonDown())
                macros[i]->setValue(engine.getMacroParameterTarget01(i),
                                    juce::dontSendNotification);
        if (page == 0 || keys.filters())
            updateCurves();
        if (page == 0)
        {
            for (int i = 0; i < 3; ++i)
                tables[i].update(composite ? silent : live, editor.current_scene, i,
                                 reach[mappingPatch.scene[editor.current_scene].osc[i].p[0].id]);
        }
        if (page == 2)
            for (int i = 0; i < 6; ++i)
                if (plots[i].update(engine.storage, engine.storage.getPatch().fx[slotAt(i)]))
                {
                    ++geometry;
                    repaint(402, 46 + i * 120, 232, 120);
                }
#if defined(__EMSCRIPTEN__)
        if (composite)
            publishView();
#endif
        const auto previousCount = live.frame.count;
        const auto now = juce::Time::getMillisecondCounterHiRes();
        bool arrived = engine.liveMonitor.snapshots.consume(live);
        if (arrived)
            liveTime = now;
        else if (now - liveTime > 500 && (live.frame.count || live.frame.peak[0] > 0))
        {
            // A suspended host sends no final silent frame. Release its keys,
            // meters and voice count instead of freezing them.
            live = silent;
            arrived = true;
        }
        updateMeters(now);
        if (composite && page == 0)
        {
            const auto *voice = followed();
            for (int i = 0; i < 3; ++i)
                tables[i].follow(voice ? voice->morph[i] : -1.f);
        }
        if (arrived)
        {
            for (auto it = starts.begin(); it != starts.end();)
            {
                if (now - it->second > 2000 &&
                    std::none_of(live.voices, live.voices + live.frame.count,
                                 [&](auto &v) { return v.id == it->first; }))
                    it = starts.erase(it);
                else
                    ++it;
            }
            for (unsigned j = 0; j < live.frame.count; ++j)
                starts.try_emplace(live.voices[j].id, now);
            auto priorNotes = keys.readout();
            keys.update(live);
            if (priorNotes != keys.readout())
                repaint(714, 803, 273, 28);
            const auto &performance = live.frame.scenes[editor.current_scene];
            if (!modWheel.isMouseButtonDown())
                modWheel.setValue(127 * performance.wheel, juce::dontSendNotification);
            if (!pitchWheel.isMouseButtonDown())
                pitchWheel.setValue(8192 * performance.bend, juce::dontSendNotification);
            if (!composite && page == 0 && (previousCount || live.frame.count))
            {
                repaint(186, 518, 912, 151);
                repaint(1099, 122, 340, 160);
            }
        }
    }
    void paintOverChildren(juce::Graphics &g) override
    {
        if (page == 0)
            for (int i = 0; i < 3; ++i)
                sources.paintUnison(g, i, waves[i].getBounds().reduced(0, 21));
    }
    void paint(juce::Graphics &g) override
    {
        g.fillAll(black);
        auto &patch = engine.storage.getPatch();
        auto &scene = patch.scene[editor.current_scene];
        g.setColour(rail);
        g.fillRect(402, 24, 272, 17);
        g.fillRect(0, 803, 185, 97);
        g.setColour(panel);
        g.fillRect(1099, 832, 340, 68);
        g.setColour(signal);
        g.fillEllipse(33.f, 18.f, 8.f, 8.f);
        for (int i = 0; i < 2; ++i)
        {
            const float level = meters[i];
            g.setColour(panel);
            g.fillRect(1366 + i * 8, 10, 6, 28);
            g.setColour(signal);
            g.fillRect(1366 + i * 8, 38 - int(28 * level), 6, int(28 * level));
        }
        for (int i = 0; i < 6; ++i)
        {
            g.setColour(muted);
            g.fillRect(14 + 4 * (i % 2), 18 + 4 * (i / 2), 1, 1);
        }
        text(g, {42, 0, 59, 44}, "Vector");
        text(g, {405, 24, 267, 17}, patchLine(), muted, juce::Justification::centredLeft);
        text(g, {994, 0, 54, 44}, "SCENE", muted);
        text(g, {0, 877, 48, 23}, "Pitch", muted);
        text(g, {44, 877, 69, 23}, "Bend", muted);
        text(g, {113, 877, 43, 23}, "Mod", muted);
        text(g, {1293, 843, 90, 22}, "Curve", muted);
        int shape = scene.portamento.porta_curve;
        g.setColour(black);
        g.fillRect(1319, 864, 38, 22);
        g.setColour(ink);
        juce::Path line;
        line.startNewSubPath(1320, 884);
        line.quadraticTo(1338, 874 + shape * 10, 1355, 865);
        g.strokePath(line, juce::PathStrokeType(1.3f));
        for (auto &section : sections)
        {
            g.setColour(panel);
            g.fillRect(section.bounds.reduced(1));
            auto r = section.bounds.withHeight(24);
            g.setColour(rail);
            g.fillRect(r.reduced(1));
            text(g, r.reduced(7, 0), section.label, ink, juce::Justification::centredLeft);
        }
        if (page == 3)
        {
            g.setColour(rail);
            // A pair that cannot be routed has no cell.
            for (auto &cell : cells)
                g.fillRect(cell->getX(), cell->getY(), 123, 20);
            g.setColour(mint);
            for (auto &cell : cells)
            {
                int w = juce::roundToInt(41 * cell->getValue());
                g.fillRect(cell->getX() + 48 + std::min(0, w), cell->getY() + 17, std::abs(w), 3);
            }
        }
        if (page <= 1)
            sources.paint(g, page == 1, sounding);
        if (page == 2)
        {
            g.setColour(black);
            g.fillRect(1, 73, 230, 105);
            g.setColour(muted);
            g.drawHorizontalLine(95, 22, 91);
            g.drawHorizontalLine(151, 22, 91);
            g.drawVerticalLine(91, 95, 152);
            g.drawHorizontalLine(123, 91, 215);
            for (int j = 0; j < 4; ++j)
            {
                Rect r =
                    j < 2 ? Rect{10, 84 + j * 56, 68, 22} : Rect{104 + (j - 2) * 63, 112, 56, 22};
                g.setColour(j == 2 ? mint : yellow);
                g.fillRect(r);
                text(g, r,
                     juce::String(j == 0   ? "A"
                                  : j == 1 ? "B"
                                  : j == 2 ? "S"
                                           : "G") +
                         " 1-4",
                     inkOn(j == 2 ? mint : yellow));
            }
            for (int i = 0; i < 6; ++i)
            {
                auto y = 46 + i * 120;
                if (!plots[i].empty())
                {
                    g.setColour(black);
                    g.fillRect(402, y + 1, 232, 118);
                }
                plots[i].paint(g, y);
                if (patch.fx[slotAt(i)].type.val.i == fxt_off)
                    text(g, {410, y + 30, 1020, 60}, "Select an effect to edit this slot", muted);
            }
        }
        if (page == 0)
        {
            text(g, {188, 495, 203, 22},
                 envelope ? "FILTER EG   /   PER VOICE" : "AMP EG   /   PER VOICE", muted);
            if (targetSource)
                text(g, {1175, 444, 150, 24},
                     ModulatorName::modulatorName(&engine.storage, modsources(targetSource), false,
                                                  editor.current_scene),
                     mintText);
            for (int j = 0; j < 3; ++j)
            {
                int y = 469 + j * 23;
                g.setColour(rail);
                g.drawHorizontalLine(y + 22, 1099, 1439);
                if (destinations[j].isEmpty())
                    continue;
                text(g, {1103, y, 170, 22}, destinations[j], ink, juce::Justification::centredLeft);
                g.setColour(black);
                g.fillRect(1277, y + 10, 86, 4);
                int width = juce::jlimit(-43, 43, int(43 * depths[j]));
                g.setColour(mint);
                g.fillRect(1320 + std::min(0, width), y + 10, std::abs(width), 4);
                text(g, {1366, y, 71, 22}, juce::String(depths[j] * 100.f, 1) + " %", mintText);
            }
            if (destinations[0].isEmpty())
                text(g, {1102, 469, 334, 22}, "Select a source and click a control to assign",
                     muted);
            if (!timeline)
            {
                text(g, {187, 670, 88, 22},
                     "A  " + compactValue(scene.adsr[envelope].a.get_display()), yellowText);
                text(g, {275, 670, 88, 22},
                     "D  " + compactValue(scene.adsr[envelope].d.get_display()), yellowText);
                text(g, {363, 670, 88, 22},
                     "S  " + compactValue(scene.adsr[envelope].s.get_display()), yellowText);
                text(g, {451, 670, 92, 22},
                     "R  " + compactValue(scene.adsr[envelope].r.get_display()), yellowText);
            }
            for (int i = 0; i < 2; ++i)
            {
                Rect r = i ? Rect{658, 518, 439, 151} : Rect{187, 518, 357, 151};
                if (timeline)
                    r = {186, i ? 576 : 518, 911, 58};
                g.setColour(black);
                g.fillRect(r);
                if (!timeline)
                {
                    g.setColour(rail);
                    for (int j = 1; j < 12; ++j)
                        g.drawVerticalLine(r.getX() + j * r.getWidth() / 12, r.getY(),
                                           r.getBottom());
                    if (i)
                        g.drawHorizontalLine(r.getCentreY(), r.getX(), r.getRight());
                    auto fill = curves[i + 2].path;
                    if (!fill.isEmpty())
                    {
                        int baseline = i ? r.getCentreY() : r.getBottom();
                        fill.lineTo(r.getRight() - 4, baseline);
                        fill.lineTo(r.getX() + 3, baseline);
                        fill.closeSubPath();
                        g.setColour((i ? mint : yellow).withAlpha(i ? .09f : .14f));
                        g.fillPath(fill);
                    }
                }
                if (!timeline && !i)
                {
                    auto &eg = scene.adsr[envelope];
                    float a = std::exp2(eg.a.val.f), d = std::exp2(eg.d.val.f), end = a + d + .35f;
                    float scale = 351.f / (end + std::exp2(eg.r.val.f));
                    for (auto t : {a, a + d, end, end + std::exp2(eg.r.val.f)})
                    {
                        float x = 189 + t * scale;
                        auto point = curves[2].path.getPointAlongPath(0);
                        juce::PathFlatteningIterator iter(curves[2].path);
                        while (iter.next())
                        {
                            point = {iter.x2, iter.y2};
                            if (iter.x2 >= x)
                                break;
                        }
                        g.setColour(black);
                        g.fillRect(point.x - 3, point.y - 3, 6.f, 6.f);
                        g.setColour(yellow);
                        g.drawRect(point.x - 3, point.y - 3, 6.f, 6.f, 1.4f);
                    }
                }
                if (timeline)
                {
                    for (int ms : {0, 500, 1000, 1400, 2000})
                    {
                        int x = 189 + 903 * ms / 2000;
                        g.setColour(ms == 1400 ? ink : rail);
                        g.drawVerticalLine(x, r.getY(), r.getBottom());
                        if (i)
                            text(g, {juce::jlimit(189, 985, x - 55), 635, 110, 18},
                                 ms == 1400 ? "Release 1.4 s" : juce::String(ms * .001, 1) + " s",
                                 muted,
                                 ms == 0      ? juce::Justification::centredLeft
                                 : ms == 2000 ? juce::Justification::centredRight
                                              : juce::Justification::centred);
                    }
                }
                g.setColour(i ? mint : yellow);
                g.strokePath(curves[i + 2].path, juce::PathStrokeType(1.6f));
                if (composite)
                    continue;
                for (unsigned j = 0; j < live.frame.count; ++j)
                {
                    const auto &v = live.voices[j];
                    if (v.scene != editor.current_scene)
                        continue;
                    const auto &eg = envelope ? v.filter : v.amp;
                    float phase =
                        i ? (lfo < 6 ? v.lfo[lfo] : live.frame.scenes[v.scene].lfo[lfo - 6])
                          : eg.phase;
                    float level = eg.level;
                    if (!i && !timeline)
                    {
                        auto &env = scene.adsr[envelope];
                        const float attack = std::exp2(env.a.val.f), decay = std::exp2(env.d.val.f);
                        const float gate = attack + decay + .35f, release = std::exp2(env.r.val.f);
                        auto start = starts.find(v.id);
                        if (eg.stage >= s_release)
                            phase = (gate + release * (1.f - eg.phase)) / (gate + release);
                        else if (start != starts.end())
                            phase = std::min(gate, float((juce::Time::getMillisecondCounterHiRes() -
                                                          start->second) *
                                                         .001)) /
                                    (gate + release);
                    }
                    if (i && !timeline)
                    {
                        phase = (2.f + phase) / 3.f;
                        juce::PathFlatteningIterator line(curves[3].path);
                        while (line.next())
                            if (line.x2 >= 661 + phase * 432)
                            {
                                level = (662 - line.y2) / 138;
                                break;
                            }
                    }
                    if (timeline)
                    {
                        auto start = starts.find(v.id);
                        if (start == starts.end())
                            continue;
                        phase = float((juce::Time::getMillisecondCounterHiRes() - start->second) /
                                      2000.);
                        if (phase > 1)
                            continue;
                        if (i)
                        {
                            juce::PathFlatteningIterator line(curves[3].path);
                            while (line.next())
                                if (line.x2 >= 189 + phase * 903)
                                {
                                    level = (631 - line.y2) / 52;
                                    break;
                                }
                        }
                        g.setColour(ink.withAlpha(.45f));
                        g.drawVerticalLine(189 + int(903 * phase), r.getY(), r.getBottom());
                    }
                    g.setColour(i ? mint : yellow);
                    g.fillEllipse(r.getX() + phase * (r.getWidth() - 6),
                                  r.getY() + (1 - level) * (r.getHeight() - 6), 6, 6);
                }
            }
            g.setColour(black);
            g.fillRect(1099, 118, 340, 167);
            for (int db : {12, 0, -12, -24, -36})
            {
                text(g, {1100, 158 - int(2.5f * db), 32, 15}, juce::String(db), muted,
                     juce::Justification::centredLeft);
            }
            for (int hz : {100, 1000, 10000})
            {
                const int x = 1100 + juce::roundToInt(338 * std::log10(hz / 20.f) / 3.f);
                g.setColour(rail);
                g.drawVerticalLine(x, 118, 285);
                text(g, {x + 1, 262, 32, 16},
                     hz < 1000 ? juce::String(hz) : juce::String(hz / 1000) + "k", muted,
                     juce::Justification::centredLeft);
            }
            g.setColour(muted);
            g.drawHorizontalLine(158, 1099, 1439);
            if (!curves[filter].path.isEmpty())
            {
                auto fill = curves[filter].path;
                fill.lineTo(1438, 284);
                fill.lineTo(1100, 284);
                fill.closeSubPath();
                g.setColour(yellow.withAlpha(.14f));
                g.fillPath(fill);
            }
            for (int f = 0; f < 2; ++f)
            {
                g.setColour(f ? mint : yellow);
                g.strokePath(curves[f].path, juce::PathStrokeType(1.6f));
                if (curves[f].path.isEmpty() || curves[f].parameters.size() < 3)
                    continue;
                // Keep the whole handle on the plot at 20 Hz and 20 kHz.
                const auto x = juce::jlimit(
                    1108.f, 1430.f,
                    1100.f +
                        338.f * std::log10(22.f * std::exp2(curves[f].parameters[2] / 12.f)) / 3.f);
                juce::PathFlatteningIterator line(curves[f].path);
                while (line.next())
                {
                    if (line.x2 < x)
                        continue;
                    auto y = juce::jlimit(126.f, 276.f, line.y2);
                    g.setColour(f == filter ? yellow : rail);
                    g.fillEllipse(x - 7, y - 7, 14.f, 14.f);
                    g.setColour(f == filter ? inkOn(yellow) : muted);
                    g.drawEllipse(x - 7, y - 7, 14.f, 14.f, 1.f);
                    text(g, {int(x) - 8, int(y) - 8, 16, 16}, juce::String(f + 1),
                         f == filter ? inkOn(yellow) : ink);
                    break;
                }
                if (composite)
                    continue;
                if (const auto *latest = followed())
                {
                    float shift = (latest->cutoff[f] - curves[f].parameters[2]) *
                                  (338.f * std::log10(2.f) / 36.f);
                    if (std::isfinite(shift) && std::abs(shift) > .5f)
                    {
                        juce::Graphics::ScopedSaveState clip(g);
                        g.reduceClipRegion(1099, 122, 340, 160);
                        float dashes[]{2, 4};
                        juce::Path path;
                        juce::PathStrokeType(1.4f).createDashedStroke(
                            path, curves[f].path, dashes, 2,
                            juce::AffineTransform::translation(shift, 0));
                        g.fillPath(path);
                    }
                }
            }
            for (unsigned j = 0; !composite && j < live.frame.count; ++j)
            {
                auto &v = live.voices[j];
                if (v.scene != editor.current_scene)
                    continue;
                for (int f = 0; f < 2; ++f)
                {
                    g.setColour(f ? mint : yellow);
                    float x =
                        1100 +
                        338 * juce::jlimit(0.f, 1.f,
                                           std::log10(22.f * std::exp2(v.cutoff[f] / 12.f)) / 3.f);
                    g.drawVerticalLine(int(x), 128, 280);
                }
            }
        }
        text(g, {714, 803, 273, 28}, keys.readout(), yellowText);
        text(g, {270, 902, 706, 22},
             status.isEmpty() ? "Double-click to reset. Right-click to edit a value or map MIDI."
                              : status,
             muted, juce::Justification::centredLeft);
        // Fixed columns: a changing digit never moves its neighbors.
        const char *readoutNames[]{"Voices", "RMS", "Peak"};
        const Rect columns[]{{1064, 902, 76, 22}, {1160, 902, 106, 22}, {1286, 902, 110, 22}};
        for (int i = 0; i < 3; ++i)
        {
            text(g, columns[i], readoutNames[i], muted, juce::Justification::centredLeft);
            text(g, columns[i], readouts[i], ink, juce::Justification::centredRight);
        }
    }
};
} // namespace VectorUI
