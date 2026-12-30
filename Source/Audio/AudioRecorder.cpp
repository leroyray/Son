#include "AudioRecorder.h"
#include "../Playlist/ClipOps.h"
#include "../Sequencer/AudioClips.h"

namespace son
{
AudioRecorder::AudioRecorder() : juce::Thread ("Son recorder") {}
AudioRecorder::~AudioRecorder() { if (running) finish(); }

juce::Result AudioRecorder::start (std::vector<Source> sources, double sampleRate)
{
    if (running) return juce::Result::fail ("already recording");
    if (sources.size() > peaks.size()) return juce::Result::fail ("Only " + juce::String (static_cast<int> (peaks.size())) + " tracks can record at once.");
    writers.clear();
    for (auto& s : sources)
    {
        if (const auto r = s.file.getParentDirectory().createDirectory(); r.failed()) return r;
        std::unique_ptr<juce::OutputStream> stream = s.file.createOutputStream();
        if (stream == nullptr) return juce::Result::fail ("Could not write to " + s.file.getFullPathName());
        auto writer = juce::WavAudioFormat().createWriterFor (stream, juce::AudioFormatWriterOptions {}.withSampleRate (sampleRate).withNumChannels (s.inputs.right >= 0 ? 2 : 1).withBitsPerSample (24));
        if (writer == nullptr) return juce::Result::fail ("Could not record at " + juce::String (sampleRate) + " Hz.");
        writers.push_back (std::move (writer));
    }
    list = std::move (sources);
    rate = sampleRate;
    ring.assign (ringFrames * 2 * list.size(), 0.0f);
    drawn.assign (list.size(), {});
    sections.clear();
    Section s;
    while (newSections.pop (s)) {}
    Level l;
    while (newLevels.pop (l)) {}
    written = taken = 0;
    frames = lost = 0;
    writeFailed = false;
    owed = 0;
    expected = -1;
    levelCount = 0;
    peaks.fill (0);
    loudest.fill (0);
    running = true;
    startThread (Priority::high);
    const juce::SpinLock::ScopedLockType lock (gate);
    open = true;
    return juce::Result::ok();
}

void AudioRecorder::capture (const float* const* inputs, int numInputs, int offset, int n, double tick, double tps) noexcept
{
    const juce::SpinLock::ScopedTryLockType lock (gate);
    if (! lock.isLocked() || ! open) return;
    if (expected < 0 || std::abs (tick - expected) > 1.5 * tps + 0.01) newSections.push ({ frames.load (std::memory_order_relaxed), tick });
    expected = tick + n * tps;

    const std::size_t count = list.size(), stride = count * 2;
    auto w = written.load (std::memory_order_relaxed);
    std::size_t space = ringFrames - (w - taken.load (std::memory_order_acquire));
    const auto frame = [&] (std::size_t at) { return ring.data() + (at & (ringFrames - 1)) * stride; };
    for (int budget = kMaxSegment * 8; owed > 0 && space > 0 && budget > 0; --budget, --owed, --space) std::fill_n (frame (w++), stride, 0.0f);

    const auto fits = owed == 0 && space >= static_cast<std::size_t> (n);
    for (std::size_t s = 0; s < count; ++s)
    {
        const auto input = [&] (int c) { return inputs != nullptr && c >= 0 && c < numInputs && inputs[c] != nullptr ? inputs[c] + offset : nullptr; };
        const float* l = input (list[s].inputs.left);
        const float* r = input (list[s].inputs.right);
        for (int i = 0; i < n; ++i)
        {
            const float a = l != nullptr ? l[i] : 0.0f, b = r != nullptr ? r[i] : 0.0f;
            peaks[s] = std::max ({ peaks[s], std::abs (a), std::abs (b) });
            if (fits) { auto* f = frame (w + static_cast<std::size_t> (i)) + s * 2; f[0] = a; f[1] = b; }
        }
        loudest[s] = std::max (loudest[s], peaks[s]);
    }
    if (fits) w += static_cast<std::size_t> (n);
    else { owed += n; lost.fetch_add (n, std::memory_order_relaxed); }
    written.store (w, std::memory_order_release);
    frames.fetch_add (n, std::memory_order_relaxed);

    if ((levelCount += n) >= levelFrames)
    {
        levelCount -= levelFrames;
        for (std::size_t s = 0; s < count; ++s) newLevels.push ({ static_cast<int> (s), std::exchange (peaks[s], 0.0f) });
    }
}

void AudioRecorder::drain()
{
    constexpr std::size_t chunk = 4096;
    std::array<float, chunk> left, right;
    const std::size_t stride = list.size() * 2;
    for (;;)
    {
        const auto t = taken.load (std::memory_order_relaxed);
        const auto n = std::min (chunk, written.load (std::memory_order_acquire) - t);
        if (n == 0) return;
        for (std::size_t s = 0; s < list.size(); ++s)
        {
            for (std::size_t i = 0; i < n; ++i)
            {
                const float* f = ring.data() + ((t + i) & (ringFrames - 1)) * stride + s * 2;
                left[i] = f[0];
                right[i] = f[1];
            }
            const float* channels[] { left.data(), right.data() };
            if (! writers[s]->writeFromFloatArrays (channels, static_cast<int> (writers[s]->getNumChannels()), static_cast<int> (n))) writeFailed = true;
        }
        taken.store (t + n, std::memory_order_release);
    }
}

void AudioRecorder::run()
{
    auto flushed = juce::Time::getMillisecondCounter();
    while (! threadShouldExit())
    {
        if (! stallWriting) drain();
        if (const auto now = juce::Time::getMillisecondCounter(); now - flushed > 1000)
        {
            flushed = now;
            for (auto& w : writers) if (! w->flush()) writeFailed = true;
        }
        wait (20);
    }
    drain();
}

void AudioRecorder::poll()
{
    Section s;
    while (newSections.pop (s))
    {
        sections.push_back (s);
        for (auto& d : drawn) d.clear();
    }
    Level l;
    while (newLevels.pop (l)) if (static_cast<std::size_t> (l.source) < drawn.size()) drawn[static_cast<std::size_t> (l.source)].push_back (l.peak);
}

AudioRecorder::Result AudioRecorder::finish()
{
    Result r;
    if (! running) return r;
    { const juce::SpinLock::ScopedLockType lock (gate); open = false; }
    signalThreadShouldExit();
    notify();
    waitForThreadToExit (-1);
    poll();
    r.sections = sections;
    r.frames = frames.load() - owed;                // silence owed at the very end is not missed
    r.lost = lost;
    r.rate = rate;
    if (writeFailed) r.error = "Writing the recording failed. Is the disk full?";
    for (std::size_t i = 0; i < list.size(); ++i) r.takes.push_back ({ list[i].track, list[i].file, loudest[i] });
    writers.clear();                                // completes the files
    ring = {};
    sections.clear();
    list.clear();
    running = false;
    return r;
}

bool placeRecording (Project& p, const AudioRecorder::Result& r, double lag)
{
    constexpr double shortest = 0.05;
    const double total = static_cast<double> (r.frames) / r.rate;

    // Passes over the same place become takes of one clip.
    struct Pass { double at, seconds; };
    struct Place { double tick; std::vector<Pass> passes; };
    std::vector<Place> places;
    for (std::size_t i = 0; i < r.sections.size(); ++i)
    {
        const auto& s = r.sections[i];
        const auto end = i + 1 < r.sections.size() ? r.sections[i + 1].frame : r.frames;
        const Pass pass { static_cast<double> (s.frame) / r.rate, static_cast<double> (end - s.frame) / r.rate };
        if (pass.seconds < shortest || total - pass.at - lag < shortest) continue;
        auto place = std::find_if (places.begin(), places.end(), [&] (auto& x) { return std::abs (x.tick - s.tick) < 1.0; });
        if (place == places.end()) place = places.insert (places.end(), Place { s.tick, {} });
        place->passes.push_back (pass);
    }
    if (places.empty()) return false;
    for (auto& t : r.takes)
    {
        const auto* track = p.findTrack (t.track);
        if (track == nullptr) continue;
        const int colour = track->colour;
        Clips made;
        for (auto& place : places)
        {
            double longest = 0;
            for (auto& pass : place.passes) longest = std::max (longest, pass.seconds);
            std::size_t chosen = 0;                                     // the last one that was not cut short
            for (std::size_t i = 0; i < place.passes.size(); ++i) if (place.passes[i].seconds > longest - shortest) chosen = i;
            AudioRegion a;
            a.source = t.file.getFullPathName().toStdString();
            a.name = track->name + (track->name.empty() ? "" : " ") + "take";
            a.colour = colour;
            a.fileSeconds = total;
            const auto start = static_cast<Tick> (std::ceil (place.tick - 1.0e-6));
            const double shift = lag + ticksToSeconds (static_cast<double> (start) - place.tick, p.bpm);
            const double early = std::max (0.0, -(place.passes[chosen].at + shift));      // a negative offset can reach before the file
            a.offset = std::max (0.0, place.passes[chosen].at + shift);
            a.seconds = std::min (longest - early, total - a.offset);
            if (a.seconds < shortest) continue;
            if (place.passes.size() > 1)
            {
                for (auto& pass : place.passes) a.takes.push_back ({ std::max (0.0, pass.at + shift) });
                a.take = static_cast<int> (chosen);
            }
            const Tick at = start + static_cast<Tick> (std::llround (secondsToTicks (early, p.bpm)));
            const Tick end = at + audioTicks (a.seconds, p.bpm);
            for (auto& c : p.clips.write())                             // what was recorded later replaces it
                if (std::any_of (made.begin(), made.end(), [&] (auto& m) { return m.id == c.id; }) && c.start < end && c.end() > at) c.muted = true;
            addAudioClip (p, t.track, at, std::move (a));
            made.push_back (p.clips->back());
        }
    }
    return true;
}
} // namespace son
