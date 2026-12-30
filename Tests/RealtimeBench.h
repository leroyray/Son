#pragma once
#include "Audio/Engine.h"
#include <chrono>
#include <cstdio>
#include <juce_audio_basics/juce_audio_basics.h>

/** Times process() on a real-time thread, as an audio device would run it, so that other
    programs on the computer do not show up as our own peaks. Returns the 99.9% time. */
inline double benchEngine (son::Engine& engine, const char* what, double seconds)
{
    struct Runner final : juce::Thread
    {
        Runner (son::Engine& e, double s) : juce::Thread ("bench"), engine (e), blocks (static_cast<int> (s * 48000 / 128)) { times.reserve (static_cast<std::size_t> (blocks)); }
        void run() override
        {
            const juce::ScopedNoDenormals noDenormals;
            std::array<float, 128> l {}, r {};
            float* out[] { l.data(), r.data() };
            for (int i = 0; i < blocks; ++i)
            {
                const auto start = std::chrono::steady_clock::now();
                engine.process (out, 2, 128);
                times.push_back (std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - start).count());
                voices = std::max (voices, engine.voiceCount());
            }
        }
        son::Engine& engine;
        int blocks, voices = 0;
        std::vector<double> times;
    } runner (engine, seconds);
    if (! runner.startRealtimeThread (juce::Thread::RealtimeOptions().withPriority (9))) runner.startThread (juce::Thread::Priority::highest);
    runner.waitForThreadToExit (-1);
    std::sort (runner.times.begin(), runner.times.end());
    const auto at = [&] (double q) { return runner.times[static_cast<std::size_t> (q * static_cast<double> (runner.times.size() - 1))]; };
    std::printf ("%s, deadline 2.667 ms, peak voices %d: median %.3f ms, 99.9%% %.3f ms, worst %.3f ms\n", what, runner.voices, at (0.5), at (0.999), at (1.0));
    return at (0.999);
}
