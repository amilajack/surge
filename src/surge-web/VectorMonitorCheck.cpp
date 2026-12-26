// SPDX-License-Identifier: GPL-3.0-or-later
// Standalone real-time regression check. Build with C++20 and no engine libraries.
#include "../common/dsp/VectorLiveState.h"
#include "../common/dsp/VectorNotes.h"
#include "../common/dsp/VectorChord.h"
#include <cstdlib>
#include <string_view>
#include <new>

static unsigned allocations{};
void *operator new(std::size_t size)
{
    ++allocations;
    if (auto *p = std::malloc(size))
        return p;
    throw std::bad_alloc();
}
void operator delete(void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }
void *operator new[](std::size_t n) { return ::operator new(n); }
void operator delete[](void *p) noexcept { std::free(p); }
void operator delete[](void *p, std::size_t) noexcept { std::free(p); }

int main()
{
    for (int root = 0; root < 12; ++root)
    {
        unsigned mask = 0;
        for (int interval : {0, 3, 7})
            mask |= 1u << ((root + interval) % 12);
        auto chord = VectorUI::identifyChord(mask, (root + 3) % 12);
        if (chord.root != root || std::string_view(chord.quality) != "m")
            return 8;
    }
    if (VectorUI::identifyChord(1, 0).root != -1 ||
        VectorUI::identifyChord(0x891, 7).root != 0)
        return 9;
    VectorUI::NoteMap map;
    const auto initial = allocations;
    int count = 0, last = -1;
    auto release = [&](int, int key, int, int32_t) {
        last = key;
        ++count;
    };
    if (map.start(2, 60, 3, 12, false, release) != 72 ||
        map.start(2, 60, 4, -12, false, release) != 48 ||
        !map.stop(-1, -1, 3, 0, false, release) || count != 1 || last != 72 ||
        !map.stop(2, 60, 4, 0, false, release) || count != 2 || last != 48)
        return 5;
    map.start(0, 60, -1, 0, true, release);
    map.start(0, 64, -1, 0, true, release);
    map.stop(0, 60, -1, 0, true, release);
    map.start(0, 67, -1, 0, true, release);
    map.stop(0, 64, -1, 0, true, release);
    map.stop(0, 67, -1, 0, true, release);
    if (count != 2 || map.start(0, 50, -1, 0, true, release) != 50 || count != 5)
        return 6;
    map.stop(0, 50, -1, 0, true, release);
    map.flush(release);
    if (count != 6 || last != 50 || map.start(1, 120, 10, 12, false, release) != -1 ||
        !map.stop(1, 120, 10, 0, false, release) || count != 6 || allocations != initial)
        return 7;
    for (const auto rate : {44100, 48000, 96000})
    {
        VectorUI::LiveMonitor monitor;
        VectorUI::LiveState state{}, result{};
        float left[32]{}, right[32]{};
        for (int i = 0; i < 32; ++i)
        {
            left[i] = i & 1 ? .5f : -.5f;
            right[i] = i == 0 ? 1.f : 0.f;
        }
        const auto before = allocations;
        if (monitor.accumulate<32>(left, right, rate))
            return 1;
        monitor.enabled = true;
        int frames = 0;
        for (int i = 0; i < rate * 8; i += 32)
        {
            if (!monitor.accumulate<32>(left, right, rate))
                continue;
            monitor.finish(state.frame, rate);
            state.frame.count = state.capacity;
            state.voices[state.capacity - 1].id = ++frames;
            monitor.snapshots.publish(state);
            if (!monitor.snapshots.consume(result) ||
                result.voices[state.capacity - 1].id != unsigned(frames) ||
                monitor.snapshots.consume(result))
                return 2;
            if (result.frame.rms[0] != .5f || result.frame.peak[1] != 1.f ||
                std::abs(result.frame.rms[1] - std::sqrt(1.f / 32)) > 1.e-6f)
                return 3;
        }
        if (frames != 480 || allocations != before)
            return 4;
    }
}
