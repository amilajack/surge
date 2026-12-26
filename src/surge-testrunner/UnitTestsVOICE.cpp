/*
 * Surge XT - a free and open source hybrid synthesizer,
 * built by Surge Synth Team
 *
 * Learn more at https://surge-synthesizer.github.io/
 *
 * Copyright 2018-2024, various authors, as described in the GitHub
 * transaction log.
 *
 * Surge XT is released under the GNU General Public Licence v3
 * or later (GPL-3.0-or-later). The license is found in the "LICENSE"
 * file in the root of this repository, or at
 * https://www.gnu.org/licenses/gpl-3.0.en.html
 *
 * Surge was a commercial product from 2004-2018, copyright and ownership
 * held by Claes Johanson at Vember Audio during that period.
 * Claes made Surge open source in September 2018.
 *
 * All source for Surge XT is available at
 * https://github.com/surge-synthesizer/surge
 */

#include <iostream>
#include <iomanip>
#include <sstream>
#include <algorithm>

#include "HeadlessUtils.h"
#include "Player.h"

#include "catch2/catch_amalgamated.hpp"

#include "UnitTestUtilities.h"

using namespace Surge::Test;

TEST_CASE("Release by Note ID", "[voice]")
{
    SECTION("Simple Sine Case")
    {
        auto s = surgeOnSine();

        auto proc = [&s]() {
            for (int i = 0; i < 5; ++i)
            {
                s->process();
            }
        };

        auto voicecount = [&s]() -> int {
            int res{0};
            for (auto sc = 0; sc < n_scenes; ++sc)
            {
                for (const auto &v : s->voices[sc])
                {
                    if (v->state.gate)
                        res++;
                }
            }
            return res;
        };

        proc();

        s->playNote(0, 60, 127, 0, 173);
        proc();
        REQUIRE(voicecount() == 1);

        s->playNote(0, 64, 127, 0, 177);
        proc();
        REQUIRE(voicecount() == 2);

        s->releaseNoteByHostNoteID(173, 0);
        proc();
        REQUIRE(voicecount() == 1);

        s->releaseNoteByHostNoteID(177, 0);
        proc();
        REQUIRE(voicecount() == 0);
    }

    SECTION("Playmode Dual Sine Case")
    {
        auto s = surgeOnSine();
        s->storage.getPatch().scenemode.val.i = sm_dual;

        auto proc = [&s]() {
            for (int i = 0; i < 5; ++i)
            {
                s->process();
            }
        };

        auto voicecount = [&s]() -> int {
            int res{0};
            for (auto sc = 0; sc < n_scenes; ++sc)
            {
                for (const auto &v : s->voices[sc])
                {
                    if (v->state.gate)
                        res++;
                }
            }
            return res;
        };

        proc();

        s->playNote(0, 60, 127, 0, 173);
        proc();
        REQUIRE(voicecount() == 2);

        s->playNote(0, 64, 127, 0, 177);
        proc();
        REQUIRE(voicecount() == 4);

        s->releaseNoteByHostNoteID(173, 0);
        proc();
        REQUIRE(voicecount() == 2);

        s->releaseNoteByHostNoteID(177, 0);
        proc();
        REQUIRE(voicecount() == 0);
    }

    for (auto pm : {pm_poly, pm_mono, pm_mono_fp, pm_mono_st, pm_mono_st_fp})
    {
        DYNAMIC_SECTION("PlayMode Sine Case " << pm << " " << play_mode_names[pm])
        {
            bool recycleNoteId = (pm == pm_mono_st || pm == pm_mono_st_fp);
            auto s = surgeOnSine();
            s->storage.getPatch().scene[0].polymode.val.i = pm;
            s->process();

            auto proc = [&s]() {
                for (int i = 0; i < 5; ++i)
                {
                    s->process();
                }
            };

            auto voicecount = [&s]() -> int {
                int res{0};
                for (auto sc = 0; sc < n_scenes; ++sc)
                {
                    for (const auto &v : s->voices[sc])
                    {
                        if (v->state.gate)
                            res++;
                    }
                }
                return res;
            };

            proc();

            s->playNote(0, 60, 127, 0, 173);
            proc();
            REQUIRE(voicecount() == 1);

            std::cout << "A" << std::endl;
            for (auto v : s->voices[0])
            {
                std::cout << v->host_note_id << " " << v->state.key << " "
                          << v->originating_host_key << std::endl;
            }

            s->playNote(0, 64, 127, 0, 177);
            proc();
            REQUIRE(voicecount() == (pm == pm_poly ? 2 : 1));
            std::cout << "B" << std::endl;
            for (auto v : s->voices[0])
            {
                std::cout << v->host_note_id << " " << v->state.key << " "
                          << v->originating_host_key << std::endl;
            }

            std::cout << "FIRST" << std::endl;
            s->releaseNoteByHostNoteID(173, 0);
            proc();
            REQUIRE(voicecount() == (recycleNoteId ? 0 : 1));

            std::cout << "SECOND" << std::endl;
            s->releaseNoteByHostNoteID(177, 0);
            proc();
            REQUIRE(voicecount() == 0);
        }
    }
}

TEST_CASE("Play and release Frequency and Note ID", "[voice]")
{
    using cmd = std::tuple<bool, float, int, int, int>;
    using tcase = std::tuple<std::string, int, bool, std::vector<cmd>>;

    // clang-format off
    // This is a list of (mode) (byKeyOrFreq) and actions
    // an action is play-or-release then key, channel, nid, exp
    // exp is the expected voice count after the action.
    auto data = std::vector<tcase>{
        {"Simple Poly", pm_poly, true,
         {
             {true, 60, 0, 184, 1},
             {false, -1, -1, 184, 0}
         }
        },
        {"Two Poly", pm_poly, true,
         {
             {true, 60, 0, 184, 1},
             {true, 65, 0, 187, 2},
             {false, -1, -1, 187, 1},
             {false, -1, -1, 184, 0}
         }
        },
        {"Two Poly Order Swapped", pm_poly, true,
         {
             {true, 60, 0, 184, 1},
             {true, 65, 0, 187, 2},
             {false, -1, -1, 184, 1},
             {false, -1, -1, 187, 0}
         }
        },
        // This are the cases that led to this test.
        // in mono_st you recycle voice ids
        {"Mono ST", pm_mono_st, true,
         {
             {true, 60, 0, 2421, 1},
             {true, 65, 0, 9324, 1}, // but 9324 is gone and we are mono
             {false, -1, -1, 9324, 1}, // so killing it doesnt matter
             {false, -1, -1, 2421, 0}
         }
        },
        {"Mono ST Order Swapped", pm_mono_st, true,
         {
             {true, 60, 0, 2421, 1},
             {true, 65, 0, 9324, 1}, // but 9324 is gone and we are mono
             {false, -1, -1, 2421, 0}, // so killing the lead voice silences us
             {false, -1, -1, 9324, 0} // and this is a no-op
         }
        },
        {"Mono FP", pm_mono_fp, false,
         {
             {true, 440, 0, 23, 1},
             {true, 550, 0, 24, 1},
             {false, -1, -1, 23, 1},
             {false, -1, -1, 24, 0}
         }
        },


        {"Mono FP Swap Order", pm_mono_fp, false,
         {
             {true, 440, 0, 23, 1},
             {true, 550, 0, 24, 1},
             {false, -1, -1, 24, 1},
             {false, -1, -1, 23, 0}
         }
        },
    };
    // clang-format on

    for (auto &d : data)
    {
        DYNAMIC_SECTION("Test Case: " << std::get<0>(d))
        {
            auto mode = std::get<1>(d);
            auto byNote = std::get<2>(d);

            auto s = surgeOnSine();
            s->storage.getPatch().scene[0].polymode.val.i = mode;

            // Process enough blocks to allow things to develop
            auto proc = [&s]() {
                for (int i = 0; i < 17; ++i)
                {
                    s->process();
                }
            };

            auto voicecount = [&s]() -> int {
                int res{0};
                for (auto sc = 0; sc < n_scenes; ++sc)
                {
                    for (const auto &v : s->voices[sc])
                    {
                        if (v->state.gate)
                            res++;
                    }
                }
                return res;
            };

            auto cmd = std::get<3>(d);
            for (auto &c : cmd)
            {
                auto [play, keyOrFreq, channel, nid, expected] = c;
                INFO("CMD " << play << " " << keyOrFreq << " " << nid);
                if (play)
                {
                    if (byNote)
                    {
                        s->playNote(channel, keyOrFreq, 90, 0, nid);
                    }
                    else
                    {
                        s->playNoteByFrequency(keyOrFreq, 90, nid);
                    }
                }
                else
                {
                    s->releaseNoteByHostNoteID(nid, 0);
                }
                proc();
                if (voicecount() != expected)
                {
                    for (auto sc = 0; sc < n_scenes; ++sc)
                    {
                        for (const auto &v : s->voices[sc])
                        {
                            std::cout << v << " " << v->state.gate << " " << v->state.key << " "
                                      << v->host_note_id << std::endl;
                        }
                    }
                }
                REQUIRE(voicecount() == expected);
            }
        }
    }
}

TEST_CASE("Vector monitor publishes active voices only while subscribed", "[voice][vector]")
{
    auto s = surgeOnSine();
    VectorUI::LiveState state{};
    s->playNote(0, 64, 100, 0);
    for (int i = 0; i < 64; ++i)
        s->process();
    REQUIRE_FALSE(s->liveMonitor.snapshots.consume(state));

    s->liveMonitor.enabled = true;
    for (int i = 0; i < 64; ++i)
        s->process();
    REQUIRE(s->liveMonitor.snapshots.consume(state));
    REQUIRE(state.frame.count == 1);
    const auto &voice = state.voices[0];
    CHECK(voice.key == 64);
    CHECK(voice.channel == 0);
    CHECK(voice.scene == 0);
    CHECK(voice.gate == 1);
    CHECK(voice.velocity == Catch::Approx(100.f / 127.f));
    CHECK(voice.amp.level > 0);
    CHECK(state.frame.rms[0] > 0);
    CHECK(state.frame.rms[0] <= state.frame.peak[0]);
    CHECK(state.frame.scenes[0].peak > 0);
    CHECK_FALSE(s->liveMonitor.snapshots.consume(state));
    s->liveMonitor.enabled = false;
    for (int i = 0; i < 64; ++i)
        s->process();
    CHECK_FALSE(s->liveMonitor.snapshots.consume(state));
}

TEST_CASE("Vector transposes before synthesis and releases by input key", "[voice][vector]")
{
    auto s = surgeOnSine();
    auto &p = s->storage.getPatch();
    p.inputTranspose.val.i = 12;
    s->playNote(0, 60, 100, 0, 101);
    s->process();
    REQUIRE(s->voices[0].size() == 1);
    auto *v = *s->voices[0].begin();
    CHECK(v->state.key == 72);
    CHECK(v->originating_host_key == 60);
    p.inputTranspose.val.i = -12;
    s->releaseNote(0, 60, 0, 101);
    CHECK_FALSE(v->state.gate);

    p.chordLatch.val.b = true;
    s->playNote(0, 64, 100, 0, 102);
    s->releaseNoteByHostNoteID(102, 0);
    CHECK(s->getNonReleasedVoices(0) == 1);
    s->playNote(0, 67, 100, 0, 103);
    CHECK(s->getNonReleasedVoices(0) == 1);
    s->releaseNote(0, 67, 0, 103);
    p.chordLatch.val.b = false;
    s->process();
    CHECK(s->getNonReleasedVoices(0) == 0);
}

TEST_CASE("Vector oscillator power clears the signal and recovers on a held note", "[voice][vector]")
{
    auto synth = surgeOnSine();
    auto &scene = synth->storage.getPatch().scene[0];
    auto rms = [&]() {
        double energy = 0;
        for (int block = 0; block < 320; ++block)
        {
            synth->process();
            if (block >= 192)
                for (auto v : synth->output[0])
                    energy += v * v;
        }
        return std::sqrt(energy / (128 * BLOCK_SIZE));
    };
    synth->playNote(0, 69, 110, 0);
    const auto playing = rms();
    REQUIRE(playing > .001);
    scene.oscillatorOff[0].val.b = true;
    CHECK(rms() < playing * .001);
    scene.oscillatorOff[0].val.b = false;
    CHECK(rms() > playing * .9);
    synth->releaseNote(0, 69, 0);
}

TEST_CASE("Vector bypass keeps slot switches and dry mix transparent", "[fx][vector]")
{
    for (auto type : {fxt_distortion, fxt_conditioner})
    {
        CAPTURE(type);
        auto synth = surgeOnSine();
        auto &patch = synth->storage.getPatch();
        setFX(synth, fxslot_ains1, type);
        patch.fx_disable.val.i = 1 << fxslot_ains2;
        patch.effectMix[fxslot_ains1].val.f = 0.f;
        synth->playNote(0, 69, 110, 0);
        // A sustained sine has almost constant energy across these windows.
        auto power = [&]() {
            double energy = 0;
            for (int block = 0; block < 512; ++block)
            {
                synth->process();
                if (block >= 256)
                    for (float sample : synth->output[0])
                        energy += sample * sample;
            }
            return energy;
        };
        const auto dry = power();
        REQUIRE(dry > .001);
        patch.effectMix[fxslot_ains1].val.f = 1.f;
        patch.sectionBypass[0].val.b = true;
        CHECK(power() == Catch::Approx(dry).epsilon(.01));
        patch.sectionBypass[0].val.b = false;
        CHECK(patch.fx_disable.val.i == (1 << fxslot_ains2));
        CHECK(std::isfinite(power()));
        CHECK(patch.fx_disable.val.i == (1 << fxslot_ains2));
        synth->releaseNote(0, 69, 0);
    }
}

TEST_CASE("Vector FM trims and bias are audible and modulation targets", "[voice][vector]")
{
    auto synth = surgeOnSine();
    auto &scene = synth->storage.getPatch().scene[0];
    for (auto *p : {&scene.waveBias, &scene.fmInput[0], &scene.fmInput[1], &scene.adsr[0].slope[0],
                    &scene.adsr[0].slope[1], &scene.adsr[0].slope[2]})
    {
        CAPTURE(p->get_storage_name());
        REQUIRE(synth->isValidModulation(p->id, ms_modwheel));
        synth->setModDepth01(p->id, ms_modwheel, 0, 0, .25f);
        CHECK(synth->getModDepth01(p->id, ms_modwheel, 0, 0) == Catch::Approx(.25f));
        synth->setModDepth01(p->id, ms_modwheel, 0, 0, 0.f);
    }
    // Compare a sine's energy in the fundamental before and after each edit.
    auto fundamental = [&]() {
        double real = 0, imag = 0, energy = 0;
        for (int block = 0; block < 384; ++block)
        {
            synth->process();
            if (block < 128)
                continue;
            for (int j = 0; j < BLOCK_SIZE; ++j)
            {
                const double angle = (block * BLOCK_SIZE + j) * 440. * 2. * std::acos(-1.) / 44100.;
                const double v = synth->output[0][j];
                real += std::cos(angle) * v;
                imag += std::sin(angle) * v;
                energy += v * v;
            }
        }
        REQUIRE(energy > .001);
        return (real * real + imag * imag) / (energy * 128 * BLOCK_SIZE);
    };
    SECTION("FM")
    {
        scene.fm_switch.val.i = fm_3to2to1;
        // Separate the modulation sidebands from the carrier and each other.
        scene.osc[1].pitch.val.f = 7.f;
        scene.osc[2].pitch.val.f = -5.f;
        scene.fm_depth.val.f = 0.f;
        synth->playNote(0, 69, 110, 0);
        const auto cascade = fundamental();
        scene.fmInput[1].val.f = -36.f;
        const auto pair = fundamental();
        scene.fmInput[0].val.f = -36.f;
        const auto single = fundamental();
        CHECK(std::abs(pair - cascade) > .005);
        CHECK(std::abs(single - pair) > .005);
    }
    SECTION("Bias")
    {
        scene.wsunit.type.val.i = 1;
        scene.wsunit.drive.val.f = 12.f;
        synth->playNote(0, 69, 110, 0);
        const auto reference = fundamental();
        scene.waveBias.val.f = .65f;
        CHECK(std::abs(reference - fundamental()) > .005);
    }
    synth->releaseNote(0, 69, 0);
}

TEST_CASE("Vector envelope curvature changes both live envelopes in either mode", "[voice][vector]")
{
    for (bool analog : {false, true})
    {
        CAPTURE(analog);
        auto synth = surgeOnSine();
        auto &scene = synth->storage.getPatch().scene[0];
        for (auto &env : scene.adsr)
        {
            env.mode.val.b = analog;
            env.a.val.f = -1.f;
            env.d.val.f = -1.f;
            env.s.val.f = .5f;
            env.r.val.f = -1.f;
        }
        // Trigger both envelopes together. With identical timings, the curved
        // amp envelope should rise above the neutral filter envelope.
        scene.adsr[0].slope[0].val.f = .75f;
        synth->liveMonitor.enabled = true;
        synth->playNote(0, 69, 110, 0);
        VectorUI::LiveState state{};
        float difference = 0;
        for (int block = 0; block < 250; ++block)
        {
            synth->process();
            if (synth->liveMonitor.snapshots.consume(state) && state.frame.count)
            {
                auto &voice = state.voices[0];
                difference = std::max(difference, voice.amp.level - voice.filter.level);
            }
        }
        CHECK(difference > .05f);
        synth->releaseNote(0, 69, 0);
    }
}
