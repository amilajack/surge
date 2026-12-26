// SPDX-License-Identifier: GPL-3.0-or-later
#include "EngineCore.h"
#include "AllocationProbe.h"
#include <iostream>
#include <chrono>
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

    // Exercise the actual publication path at capacity, including the output
    // FIFO used by the keyboard spectrum. Keep host ids distinct across channels.
    s.allSoundOff();
    for (int i = 0; i < 512; ++i)
        s.process();
    check(engine.loadState(clean.data(), clean.size()), "reset before stress run");
    p.polylimit.val.i = 64;
    s.mpeEnabled = true;
    s.liveMonitor.enabled = true;
    s.storage.audioOut.subscribe();
    for (int i = 0; i < 64; ++i)
        s.playNote(1 + i % 15, 28 + i, 48 + i, 0, 200 + i);
    for (int i = 1; i <= 15; ++i)
    {
        s.channelAftertouch(i, i * 8);
        s.channelController(i, 74, i * 7);
        s.pitchBend(i, i * 384);
    }
    for (int i = 0; i < 128; ++i)
        s.process();
    check(s.getNonReleasedVoices(0) == 64, "64 active voices");
    check(s.liveMonitor.snapshots.consume(live) && live.frame.count == 64, "64 voice snapshot");
    check(live.frame.channels[15].pressure > live.frame.channels[1].pressure &&
              live.frame.channels[15].bend > live.frame.channels[1].bend &&
              live.frame.channels[15].timbre > live.frame.channels[1].timbre,
          "MPE channel expression");
    s.storage.audioOut.popall();
    unsigned frames = 0;
    constexpr int blocks = 1536;
    const auto start = std::chrono::steady_clock::now();
    for (int block = 0; block < blocks; ++block)
    {
        AllocationProbe::begin();
        s.process();
        const bool heapOK = AllocationProbe::end();
        check(heapOK, "64-voice block allocated");
        if (s.liveMonitor.snapshots.consume(live))
        {
            ++frames;
            check(live.frame.count == 64, "voice lost during monitoring");
            check(std::isfinite(live.frame.rms[0]) && live.frame.rms[0] > 0.f,
                  "missing or invalid 64-voice signal");
            for (const auto &v : live.voices)
                check(v.gate && v.key >= 28 && v.key <= 91 && std::isfinite(v.pitch) &&
                          std::isfinite(v.amp.level), "invalid voice");
            auto samples = s.storage.audioOut.popall();
            check(!samples.first.empty() && samples.first.size() == samples.second.size(),
                  "missing scope data");
        }
    }
    const auto elapsed = std::chrono::duration<double>(std::chrono::steady_clock::now() - start);
    const double seconds = blocks * BLOCK_SIZE / 48000.;
    check(std::abs(frames - 60 * seconds) < 1.01, "monitor cadence");
    std::cout << "64 voices, " << frames << " snapshots, " << seconds / elapsed.count()
              << "x real time on this host\n";
    s.storage.audioOut.unsubscribe();
    for (int i = 0; i < 64; ++i)
        s.releaseNoteByHostNoteID(200 + i, 0);
    check(s.getNonReleasedVoices(0) == 0, "release all host ids");
    std::cout << "Vector state, polyphony, live voices, note mapping and heap checks passed\n";
}
