// SPDX-License-Identifier: AGPL-3.0-only
#pragma once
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
    Sources sources;
    LiveState live{};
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
        b.setColour(juce::TextButton::textColourOffId, selected ? black : ink);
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
        control({0, 105, 94, 80}, s.level_ring_12, "1 × 2");
        row({0, 189, 94, 26}, {&s.mute_ring_12, &s.solo_ring_12});
        control({0, 276, 94, 80}, s.level_ring_23, "2 × 3");
        row({0, 360, 94, 26}, {&s.mute_ring_23, &s.solo_ring_23});
        control({1004, 100, 94, 80}, s.noise_colour, "Color");
        control({1004, 190, 94, 80}, s.level_noise, "Level");
        control({1004, 315, 94, 80}, s.level_pfg, "Pre gain");
        Parameter *levels[]{&s.level_o1, &s.level_o2, &s.level_o3};
        for (int i = 0; i < 3; ++i)
        {
            int x = 94 + i * 303;
            auto &o = s.osc[i];
            section({x, 46, 303, 398}, "OSC " + juce::String(i + 1));
            control({x + 66, 46, 235, 24}, o.type, "Type");
            row({x, 72, 302, 27}, {&o.octave, &o.pitch, &o.keytrack, &o.retrigger});
            for (int k = 0; k < n_osc_params; ++k)
                control({x + k % 4 * 75, 282 + k / 4 * 80, 75, 80}, o.p[k]);
            control({x + 225, 362, 75, 80}, *levels[i], "Level");
        }
        auto &f = s.filterunit[filter];
        section({1098, 46, 342, 398}, "");
        for (int i = 0; i < 2; ++i)
            button(
                {1099 + i * 90, 46, 90, 24}, "FILTER " + juce::String(i + 1),
                [this, i] {
                    filter = i;
                    pending = true;
                },
                filter == i);
        row({1098, 71, 342, 25}, {&f.type, &f.subtype});
        control({1098, 97, 342, 24}, s.filterblock_configuration, "Routing");
        row({1098, 284, 342, 78},
            {&f.cutoff, &f.resonance, &f.envmod, &f.keytrack, &s.filter_balance});
        row({1098, 362, 342, 80}, {&s.wsunit.type, &s.wsunit.drive, &s.feedback, &s.lowcut});
        section({0, 444, 185, 356}, "MACROS");
        for (int i = 0; i < 8; ++i)
        {
            auto &slider = *macros[i];
            auto name = juce::String(engine.storage.getPatch().CustomControllerLabel[i]);
            slider.setTitle(juce::String(i + 1) + "  " +
                            (name.isEmpty() || name == "-" ? "Macro" : name));
            slider.setBounds(4 + (i % 2) * 90, 473 + (i / 2) * 80, 86, 73);
            slider.setVisible(true);
        }
        section({185, 444, 360, 356}, "");
        for (int i = 0; i < 2; ++i)
            button(
                {186 + i * 110, 444, 110, 26}, i ? "FILTER EG" : "AMP EG",
                [this, i] {
                    envelope = i;
                    pending = true;
                },
                envelope == i);
        auto &e = s.adsr[envelope];
        control({410, 444, 134, 26}, e.mode, "Mode");
        row({185, 676, 360, 78}, {&e.a, &e.d, &e.s, &e.r, &s.vca_velsense});
        row({185, 755, 360, 40}, {&e.a_s, &e.d_s, &e.r_s});
        section({545, 444, 553, 356}, "");
        for (int i = 0; i < 12; ++i)
            button(
                {546 + i * 46, 444, 46, 26},
                juce::String(i < 6 ? "V" : "S") + juce::String(1 + i % 6),
                [this, i] {
                    lfo = i;
                    pending = true;
                },
                lfo == i);
        auto &m = s.lfo[lfo];
        row({546, 471, 550, 26}, {&m.shape, &m.trigmode, &m.unipolar});
        row({546, 633, 550, 80}, {&m.rate, &m.start_phase, &m.deform, &m.magnitude});
        row({546, 715, 550, 80}, {&m.delay, &m.attack, &m.hold, &m.decay, &m.sustain, &m.release});
        section({1098, 444, 342, 356}, "SCENE  /  OUTPUT");
        row({1098, 473, 342, 28}, {&s.polymode, &s.keytrack_root});
        row({1098, 514, 342, 86}, {&s.octave, &s.pitch, &s.drift, &s.volume, &s.pan, &s.width});
        row({1098, 610, 342, 78},
            {&s.send_level[0], &s.send_level[1], &s.send_level[2], &s.send_level[3]});
        row({1098, 700, 342, 84}, {&s.fm_switch, &s.fm_depth, &s.portamento});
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
        const char *names[]{"OSC 1", "OSC 2", "OSC 3", "RING 1 × 2", "RING 2 × 3", "NOISE"};
        for (int i = 0; i < 6; ++i)
        {
            int x = i * 240;
            section({x, 46, 240, 410}, names[i]);
            for (int j = 0; j < 4; ++j)
                control({x + 25, 181 + j * 68, 190, 66}, *inputs[i][j]);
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
    static constexpr int order[]{0, 1, 8, 9, 2, 3, 10, 11, 4, 5, 12, 13, 6, 7, 14, 15};
    void fx(SurgePatch &patch)
    {
        const char *groups[]{"SCENE A", "SCENE B", "SENDS", "GLOBAL"};
        section({0, 46, 232, 754}, "SIGNAL PATH");
        control({0, 77, 231, 34}, patch.fx_bypass, "Bypass");
        for (int i = 0; i < 16; ++i)
        {
            button(
                {0, 115 + i * 42, 231, 40},
                juce::String(groups[i / 4]) + " " + juce::String(i % 4 + 1) + "   " +
                    patch.fx[order[i]].type.get_display(),
                [this, i] {
                    rack = i;
                    pending = true;
                },
                rack == i);
        }
        for (int i = 0; i < 6; ++i)
        {
            int index = (rack + i) % 16, y = 46 + i * 125;
            auto &slot = patch.fx[order[index]];
            section({232, y, 1208, 125},
                    juce::String(groups[index / 4]) + " " + juce::String(index % 4 + 1));
            control({233, y + 30, 230, 35}, slot.type, "Effect");
            if (slot.type.val.i == fxt_distortion || slot.type.val.i == fxt_conditioner)
                control({233, y + 70, 230, 35}, patch.effectMix[order[index]], "Mix");
            else
                control({233, y + 70, 230, 35}, slot.return_level, "Return");
            for (int k = 0; k < n_fx_params; ++k)
                control({670 + 64 * k, y + 28, 64, 92}, slot.p[k]);
        }
    }
    std::array<std::unique_ptr<Macro>, 8> macros;
    std::array<Reach, n_total_params> reach{};
    void updateRouting()
    {
        auto &patch = engine.storage.getPatch();
        int sc = editor.current_scene;
        auto &scene = patch.scene[sc];
        int wheelCount = 0;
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
    };
    std::array<Curve, 4> curves;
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
            curve.path.clear();
            std::vector<juce::Point<float>> response;
            if (f.type.val.i != 0)
            {
                sst::filters::FilterPlotter plotter(12);
                sst::filters::FilterPlotParameters settings;
                settings.inputAmplitude *= std::exp2(s.level_pfg.val.f / 18.f);
                auto data = plotter.plotFilterMagnitudeResponse(
                    static_cast<sst::filters::FilterType>(f.type.val.i),
                    static_cast<sst::filters::FilterSubType>(f.subtype.val.i), cutoff, res,
                    settings);
                bool start = true;
                for (size_t k = 0; k < data.first.size(); ++k)
                {
                    float hz = data.first[k], db = data.second[k];
                    if (hz < 20 || hz > 20000 || !std::isfinite(db))
                        continue;
                    response.emplace_back(69.f + 12.f * std::log2(hz / 440.f), db);
                    float x = 1100 + 338 * std::log10(hz / 20.f) / 3.f;
                    float y = juce::jlimit(124.f, 280.f, 158.f - 2.5f * db);
                    if (start)
                        curve.path.startNewSubPath(x, y);
                    else
                        curve.path.lineTo(x, y);
                    start = false;
                }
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
            curve.path.clear();
            ADSRModulationSource adsr;
            std::unique_ptr<LFOModulationSource> source;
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
                float x = (i ? 548.f : 189.f) + (i ? 545.f : 351.f) * j / blocks;
                float y = (i ? 627.f : 664.f) - juce::jlimit(0.f, 1.f, v) * (i ? 124.f : 185.f);
                if (timeline)
                {
                    x = 189.f + 903.f * j / blocks;
                    y = (i ? 610.f : 552.f) - juce::jlimit(0.f, 1.f, v) * 52.f;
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
    static constexpr int rows = 26;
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
            label += count ? "   " + juce::String(count) : "   Unused";
            sourceButtons[m]->setButtonText(label);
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
                {2, 150 + (m - first) * 25, maxOut > 1 ? 158 : 185, 25}, "Source",
                [this, m] { arm(m); }, armed == m);
            sourceButtons[m]->addMouseListener(this, false);
            if (maxOut > 1)
                button({160, 150 + (m - first) * 25, 27, 25}, ">", [this, m, maxOut] {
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
            control({x, 75, 124, 73}, *p);
            for (int j = 0; j < end - first; ++j)
            {
                auto ms = modsources(first + j);
                int output = outputs[first + j];
                if (!engine.isValidModulation(p->id, ms))
                    continue;
                auto &cell = *cells.emplace_back(std::make_unique<juce::Slider>());
                if (p->id == pinnedTarget && ms == pinnedSource)
                    cell.setColour(juce::Slider::textBoxOutlineColourId, yellow);
                cell.setSliderStyle(juce::Slider::LinearBar);
                cell.setRange(-1, 1, .001);
                cell.setColour(juce::Slider::trackColourId, mint.withAlpha(.5f));
                cell.setTextBoxStyle(juce::Slider::TextBoxLeft, false, 65, 21);
                cell.setDoubleClickReturnValue(true, 0);
                int sc = editor.current_scene;
                cell.setTitle(
                    juce::String(ModulatorName::modulatorName(&engine.storage, ms, false, sc)) +
                    " to " + p->get_full_name());
                cell.setValue(engine.getModDepth01(p->id, ms, sc, output),
                              juce::dontSendNotification);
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
                };
                cell.setBounds(x, 150 + j * 25, 98, 23);
                bool off = engine.isModulationMuted(p->id, ms, sc, output);
                auto *mute = button(
                    {x + 99, 149 + j * 25, 25, 25}, "M",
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
        int n = keys.nearestKey(x);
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
        else if (!timeline && Rect{186, 472, 358, 200}.contains(pos))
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
        int sc = editor.current_scene;
        auto &s = p.scene[sc];
        const char *tabs[]{"Osc", "Mix", "FX", "Matrix", "Global"};
        for (int i = 0; i < 5; ++i)
            button(
                {108 + i * 57, 4, 57, 36}, tabs[i],
                [this, i] {
                    page = i;
                    pending = true;
                },
                page == i);
        patchButton =
            button({404, 4, 225, 36}, p.name, [this] { editor.patchSelector->showClassicMenu(); });
        button({630, 4, 34, 36}, "<", [this] { editor.loadPatchWithDirtyCheck(false, false); });
        button({665, 4, 34, 36}, ">", [this] { editor.loadPatchWithDirtyCheck(true, false); });
        button({700, 4, 60, 36}, "Save",
               [this] { editor.showOverlay(SurgeGUIEditor::SAVE_PATCH); });
        button({765, 4, 56, 36}, "Undo", [this] { editor.undoManager()->undo(); });
        button({822, 4, 56, 36}, "Redo", [this] { editor.undoManager()->redo(); });
        for (int i = 0; i < 2; ++i)
            button(
                {885 + i * 67, 4, 65, 36}, i ? "Scene B" : "Scene A",
                [this, i] { editor.changeSelectedScene(i); }, sc == i);
        control({1021, 4, 136, 36}, p.scenemode, "Mode");
        control({1158, 4, 104, 36}, p.polylimit, "Poly");
        control({1263, 4, 124, 36}, p.volume, "Main");
        button({1390, 4, 47, 36}, "More", [this] { editor.showVectorControls(false); });
        switch (page)
        {
        case 0:
            osc(s);
            for (int i = 0; i < 3; ++i)
            {
                auto &w = waves[i];
                w.setBounds(95 + i * 303, 101, 300, 179);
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
            section({0, 46, 720, 754}, "GLOBAL");
            row({12, 100, 695, 80},
                {&p.character, &p.scenemode, &p.splitpoint, &p.polylimit, &p.volume});
            row({12, 200, 695, 80}, {&s.polymode, &s.pbrange_dn, &s.pbrange_up, &s.keytrack_root});
            section({0, 310, 720, 490}, "VECTOR ENGINE");
            row({12, 350, 695, 80}, {&s.fmInput[0], &s.fmInput[1], &s.sceneLimit});
            row({12, 455, 695, 80},
                {&s.oscillatorOff[0], &s.oscillatorOff[1], &s.oscillatorOff[2]});
            row({12, 565, 695, 80}, {&p.sectionBypass[0], &p.sectionBypass[1], &p.sectionBypass[2],
                                     &p.sectionBypass[3]});
            row({12, 665, 695, 80}, {&p.inputTranspose, &p.chordLatch, &s.waveBias});
            section({720, 46, 720, 754}, "EDITORS");
            for (int i = 0; i < 2; ++i)
            {
                auto &curve = s.adsr[i].slope;
                row({734, 500 + i * 104, 680, 84}, {&curve[0], &curve[1], &curve[2]});
            }
            int overlayY = 90;
            for (auto entry :
                 std::initializer_list<std::pair<const char *, SurgeGUIEditor::OverlayTags>>{
                     {"Tuning", SurgeGUIEditor::TUNING_EDITOR},
                     {"Formula", SurgeGUIEditor::FORMULA_EDITOR},
                     {"Wavetable script", SurgeGUIEditor::WTS_EDITOR},
                     {"MSEG", SurgeGUIEditor::MSEG_EDITOR},
                     {"Oscilloscope", SurgeGUIEditor::OSCILLOSCOPE},
                     {"Shortcuts", SurgeGUIEditor::KEYBINDINGS_EDITOR}})
                button({734, (overlayY += 60) - 60, 680, 48}, entry.first,
                       [this, entry] { editor.showOverlay(entry.second); });
            break;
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
        button({2, 804, 115, 28}, "Tuning",
               [this] { editor.showOverlay(SurgeGUIEditor::TUNING_EDITOR); });
        button({118, 804, 116, 28}, "Scope",
               [this] { editor.showOverlay(SurgeGUIEditor::OSCILLOSCOPE); });
        control({240, 804, 180, 28}, p.splitpoint, "Split");
        button({988, 804, 110, 28}, "Keys", [this] { keys.menu(); });
        control({1100, 804, 165, 28}, s.keytrack_root, "Keytrack");
        control({1266, 804, 172, 28}, s.portamento, "Portamento");
        repaint();
    }

  public:
    Panel(SurgeGUIEditor &e, SurgeSynthesizer &s)
        : editor(e), engine(s), keys(e.juceEditor->processor.midiKeyboardState, s.storage)
    {
        setOpaque(true);
        setFocusContainerType(juce::Component::FocusContainerType::keyboardFocusContainer);
        for (int i = 0; i < 8; ++i)
        {
            macros[i] = std::make_unique<Macro>();
            auto &m = *macros[i];
            m.setTitle("Macro " + juce::String(i + 1));
            m.setSliderStyle(juce::Slider::RotaryVerticalDrag);
            m.setRange(0, 1, .001);
            m.setTextBoxStyle(juce::Slider::NoTextBox, true, 0, 0);
            m.setColour(juce::Slider::rotarySliderFillColourId, yellow);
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
        keys.setColour(juce::MidiKeyboardComponent::whiteNoteColourId, juce::Colour(0xff414145));
        keys.setColour(juce::MidiKeyboardComponent::blackNoteColourId, black);
        keys.setColour(juce::MidiKeyboardComponent::keyDownOverlayColourId, yellow);
        keys.setColour(juce::MidiKeyboardComponent::textLabelColourId, ink);

        keys.setBounds(0, 833, 1440, 68);
        addAndMakeVisible(keys);
    }
    ~Panel() override
    {
        for (auto &wave : waves)
            wave.removeMouseListener(this);
        endGesture();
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
    void tick()
    {
        keys.updateAudio(isVisible(), editor.isAnyOverlayPresent(SurgeGUIEditor::OSCILLOSCOPE));
        if (!isVisible())
            return;
        auto &mappingPatch = engine.storage.getPatch();
        keys.mappingValues(mappingPatch.splitpoint.val.i,
                           mappingPatch.scene[editor.current_scene].keytrack_root.val.i);
        keys.setTrackColour(editor.juceEditor->processor.vectorTrackColour);
        if (pending || !patchButton)
            rebuild();

        if (patchButton->getButtonText() != juce::String(engine.storage.getPatch().name))
            patchButton->setButtonText(engine.storage.getPatch().name);
        updateRouting();
        if (page <= 1 && sources.update(engine.storage, editor.current_scene, waves))
        {
            if (page == 1)
                repaint(0, 70, 1440, 730);
            else
            {
                repaint(0, 70, 94, 206);
                repaint(1004, 70, 94, 30);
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
                tables[i].update(live, editor.current_scene, i,
                                 reach[mappingPatch.scene[editor.current_scene].osc[i].p[0].id]);
        }
        if (page == 2)
            for (int i = 0; i < 6; ++i)
                if (plots[i].update(engine.storage,
                                    engine.storage.getPatch().fx[order[(rack + i) % 16]]))
                    repaint(463, 83 + i * 125, 206, 68);
        const auto previousCount = live.frame.count;
        const auto oldPeak = live.frame.peak[0], oldRms = live.frame.rms[0];
        if (engine.liveMonitor.snapshots.consume(live))
        {
            const auto now = juce::Time::getMillisecondCounterHiRes();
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
                repaint(420, 801, 568, 31);
            if (oldPeak != live.frame.peak[0] || oldRms != live.frame.rms[0] ||
                previousCount != live.frame.count)
                repaint(980, 902, 460, 22);
            if (page == 0 && (previousCount || live.frame.count))
            {
                repaint(186, 472, 358, 200);
                repaint(546, 497, 551, 135);
                repaint(1099, 122, 340, 160);
            }
        }
    }
    void paint(juce::Graphics &g) override
    {
        g.fillAll(black);
        text(g, {0, 0, 108, 44}, "Vector");
        for (auto &section : sections)
        {
            g.setColour(panel);
            g.fillRect(section.bounds.reduced(1));
            auto r = section.bounds.withHeight(24);
            g.setColour(rail);
            g.fillRect(r.reduced(1));
            text(g, r.reduced(7, 0), section.label, ink, juce::Justification::centredLeft);
        }
        if (page <= 1)
            sources.paint(g, page == 1);
        if (page == 2)
            for (int i = 0; i < 6; ++i)
                plots[i].paint(g, 46 + i * 125);
        if (page == 0)
        {
            for (int i = 0; i < 2; ++i)
            {
                Rect r = i ? Rect{546, 497, 551, 135} : Rect{186, 472, 358, 200};
                if (timeline)
                    r = {186, i ? 555 : 497, 911, 58};
                g.setColour(black);
                g.fillRect(r);
                if (timeline)
                {
                    for (int ms : {0, 500, 1000, 1400, 2000})
                    {
                        int x = 189 + 903 * ms / 2000;
                        g.setColour(ms == 1400 ? ink : rail);
                        g.drawVerticalLine(x, r.getY(), r.getBottom());
                        if (i)
                            text(g, {juce::jlimit(189, 985, x - 55), 613, 110, 18},
                                 ms == 1400 ? "Release 1.4 s" : juce::String(ms * .001, 1) + " s",
                                 muted);
                    }
                }
                g.setColour(i ? mint : yellow);
                g.strokePath(curves[i + 2].path, juce::PathStrokeType(1.6f));
                for (unsigned j = 0; j < live.frame.count; ++j)
                {
                    const auto &v = live.voices[j];
                    if (v.scene != editor.current_scene)
                        continue;
                    const auto &eg = envelope ? v.filter : v.amp;
                    float phase =
                        i ? (lfo < 6 ? v.lfo[lfo] : live.frame.scenes[v.scene].lfo[lfo - 6])
                          : eg.phase;
                    float level = i ? .5f : eg.level;
                    if (timeline)
                    {
                        auto start = starts.find(v.id);
                        if (start == starts.end())
                            continue;
                        phase = float((juce::Time::getMillisecondCounterHiRes() - start->second) /
                                      2000.);
                        if (phase > 1)
                            continue;
                        g.setColour(ink.withAlpha(.45f));
                        g.drawVerticalLine(189 + int(903 * phase), r.getY(), r.getBottom());
                    }
                    g.setColour(i ? mint : yellow);
                    g.fillEllipse(r.getX() + phase * (r.getWidth() - 6),
                                  r.getY() + (1 - level) * (r.getHeight() - 6), 6, 6);
                }
            }
            g.setColour(black);
            g.fillRect(1099, 122, 340, 160);
            for (int f = 0; f < 2; ++f)
            {
                g.setColour(f ? mint : yellow);
                g.strokePath(curves[f].path, juce::PathStrokeType(1.6f));
                if (curves[f].path.isEmpty() || curves[f].parameters.size() < 3)
                    continue;
                const Voice *latest = nullptr;
                for (unsigned j = 0; j < live.frame.count; ++j)
                    if (live.voices[j].scene == editor.current_scene &&
                        (!latest || latest->id < live.voices[j].id))
                        latest = &live.voices[j];
                if (latest)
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
            for (unsigned j = 0; j < live.frame.count; ++j)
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
        text(g, {421, 802, 565, 30}, keys.readout(), yellow);
        text(g, {270, 902, 706, 22}, status, muted, juce::Justification::centredLeft);
        text(g, {980, 902, 456, 22},
             "Voices  " + juce::String(int(live.frame.count)) + "      RMS  " +
                 juce::Decibels::toString(juce::Decibels::gainToDecibels(live.frame.rms[0])) +
                 "      Peak  " +
                 juce::Decibels::toString(juce::Decibels::gainToDecibels(live.frame.peak[0])),
             ink);
    }
};
} // namespace VectorUI
