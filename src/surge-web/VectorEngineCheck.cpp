// SPDX-License-Identifier: GPL-3.0-or-later
#include "EngineCore.h"
#include "AllocationProbe.h"
#include <iostream>
#include <set>
#include <stdexcept>

static void check(bool condition, const char *what)
{
    if (!condition)
        throw std::runtime_error(what);
}

int main(int argc, char **argv)
{
    if (argc != 2)
        return 2;
    Surge::Web::EngineCore engine(48000, SurgeStorage::SurgeStorageConfig::fromDataPath(argv[1]));
    auto &s = *engine.synth;
    auto &p = s.storage.getPatch();
    auto &a = p.scene[0];
    std::set<std::string> names;
    check(p.param_ptr.size() == n_total_params, "parameter count");
    for (auto *parameter : p.param_ptr)
        check(names.insert(parameter->get_storage_name()).second, parameter->get_storage_name());
    check(a.sceneLimit.val.i == 0 && !p.chordLatch.val.b && p.inputTranspose.val.i == 0 &&
              a.waveBias.val.f == 0 && a.fmInput[0].val.f == 0 && p.effectMix[0].val.f == 1,
          "new controls must default to upstream sound");

    auto clean = engine.saveState();
    p.inputTranspose.val.i = 12;
    p.chordLatch.val.b = true;
    p.sectionBypass[3].val.b = true;
    p.effectMix[2].val.f = .25f;
    a.sceneLimit.val.i = 4;
    a.waveBias.val.f = .35f;
    a.oscillatorOff[2].val.b = true;
    a.adsr[0].slope[0].val.f = -.5f;
    a.fmInput[1].val.f = -12.f;
    auto edited = engine.saveState();
    check(engine.loadState(clean.data(), clean.size()), "load clean state");
    check(a.sceneLimit.val.i == 0 && p.inputTranspose.val.i == 0 && !p.chordLatch.val.b,
          "restore defaults");
    check(engine.loadState(edited.data(), edited.size()), "restore edited state");
    check(p.inputTranspose.val.i == 12 && p.chordLatch.val.b && p.sectionBypass[3].val.b &&
              p.effectMix[2].val.f == .25f && a.sceneLimit.val.i == 4 &&
              std::abs(a.waveBias.val.f - .35f) < 1.e-5f && a.oscillatorOff[2].val.b &&
              a.adsr[0].slope[0].val.f == -.5f && a.fmInput[1].val.f == -12.f,
          "patch round trip");
    check(s.effectivePolyphony(0) == 4, "scene cap");
    s.liveMonitor.enabled = true;
    s.playNote(0, 60, 100, 0, 101);
    for (int block = 0; block < 64; ++block)
        s.process();
    VectorUI::LiveState live{};
    check(s.liveMonitor.snapshots.consume(live), "live frame");
    check(live.frame.count && live.voices[0].key == 72, "transposed key");
    p.inputTranspose.val.i = -12;
    s.releaseNoteByHostNoteID(101, 0);
    check(s.getNonReleasedVoices(0) == 1, "chord stays held");
    s.playNote(0, 67, 100, 0, 102);
    check(s.getNonReleasedVoices(0) == 1, "next chord replaces previous");
    s.releaseNote(0, 67, 0, 102);
    p.chordLatch.val.b = false;
    s.process();
    check(s.getNonReleasedVoices(0) == 0, "unlatch releases chord");
    // Retire previous release tails before measuring the held-voice steady state.
    for (int i = 0; i < 4096 && !s.voices[0].empty(); ++i)
        s.process();
    check(s.voices[0].empty(), "released voices retired");
    s.playNote(1, 64, 100, 0, 103);
    for (int block = 0; block < 32; ++block)
        s.process();
    AllocationProbe::begin();
    for (int block = 0; block < 128; ++block)
        s.process();
    const bool cleanHeap = AllocationProbe::end();
    if (!cleanHeap)
        std::cerr << AllocationProbe::allocations << " allocations, "
                  << AllocationProbe::deallocations << " frees\n";
    check(cleanHeap, "steady processing allocated memory");
    std::cout << "Vector state, polyphony, live voices, note mapping and heap checks passed\n";
}
