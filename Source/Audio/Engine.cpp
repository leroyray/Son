#include "Engine.h"
#include <numbers>

namespace son
{
namespace { constexpr double kSampleEpsilon = 1.0e-6; }   // absorbs rounding when a tick lands exactly on a sample

Engine::~Engine()
{
    delete pending.exchange (nullptr);
    delete plan;
    collectGarbage();
}

void Engine::setSampleRate (double rate) noexcept
{
    locate (currentTick());
    sampleRate = rate;
    tps = ticksPerSample (bpm, sampleRate);
}

void Engine::publish (std::unique_ptr<RenderPlan> next)
{
    // A plan the audio thread never picked up comes straight back and is freed here.
    delete pending.exchange (next.release(), std::memory_order_acq_rel);
    collectGarbage();
}

void Engine::collectGarbage()
{
    RenderPlan* old = nullptr;
    while (retired.pop (old)) delete old;
}

void Engine::acceptPlan() noexcept
{
    if (pending.load (std::memory_order_relaxed) == nullptr || ! retired.hasSpace()) return;
    auto* next = pending.exchange (nullptr, std::memory_order_acq_rel);
    if (next == nullptr) return;
    if (plan != nullptr) retired.push (plan);
    plan = next;
    if (plan->bpm != bpm) setTempo (plan->bpm);

    // Channels may have moved or gone.
    for (int i = 0; i < numActive;)
    {
        active[static_cast<std::size_t> (i)].channel = channelIndex (active[static_cast<std::size_t> (i)].channelId);
        if (active[static_cast<std::size_t> (i)].channel < 0) active[static_cast<std::size_t> (i)] = active[static_cast<std::size_t> (--numActive)];
        else ++i;
    }
}

int Engine::channelIndex (Id id) const noexcept
{
    if (plan != nullptr)
        for (std::size_t i = 0; i < plan->channels.size(); ++i)
            if (plan->channels[i].settings.id == id) return static_cast<int> (i);
    return -1;
}

void Engine::setTempo (double newBpm) noexcept
{
    const double before = tps;
    const Tick keep = nextTick;
    locate (currentTick());
    nextTick = keep;
    bpm = newBpm;
    tps = ticksPerSample (bpm, sampleRate);
    for (int i = 0; i < numActive; ++i)
    {
        auto& n = active[static_cast<std::size_t> (i)];
        n.offSample = clock + std::llround (static_cast<double> (n.offSample - clock) * before / tps);
    }
}

void Engine::locate (double tick) noexcept
{
    anchorTick = tick;
    samplesSinceAnchor = 0;
    nextTick = static_cast<Tick> (std::ceil (tick - kSampleEpsilon));
}

std::int64_t Engine::samplesUntil (Tick t) const noexcept
{
    return static_cast<std::int64_t> (std::ceil ((static_cast<double> (t) - anchorTick) / tps - kSampleEpsilon)) - samplesSinceAnchor;
}

void Engine::releaseEverything() noexcept
{
    numActive = 0;
    for (int pitch = 0; pitch < 128; ++pitch) liveNoteOff (pitch);
    if (plan != nullptr)
        for (auto& c : plan->channels) c.runtime->releaseAll (c.settings);
}

void Engine::liveNoteOff (int pitch) noexcept
{
    auto& n = live[static_cast<std::size_t> (pitch)];
    if (! n.held) return;
    n.held = false;
    if (const int c = channelIndex (n.channelId); c >= 0) { auto& channel = plan->channels[static_cast<std::size_t> (c)]; channel.runtime->noteOff (channel.settings, n.noteId); }
    if (n.record)
    {
        const auto length = std::llround (static_cast<double> (clock - n.onSample) * tps);
        recorded.push ({ n.channelId, { n.start, std::max<Tick> (kPPQ / 32, length), pitch, n.velocity, 1.0f, false } });
    }
}

void Engine::handle (const EngineCommand& c) noexcept
{
    using Type = EngineCommand::Type;
    if (c.type != Type::noteOff) atEnd = false;
    switch (c.type)
    {
        case Type::play:
            if (transport == TransportState::playing || transport == TransportState::countIn) break;
            if (recording.load (std::memory_order_relaxed) && countInEnabled.load (std::memory_order_relaxed))
            {
                transport = TransportState::countIn;
                countInSamples = 0;
                countInBeat = 0;
            }
            else transport = TransportState::playing;
            break;
        case Type::pause:
            releaseEverything();
            transport = transport == TransportState::stopped ? TransportState::stopped : TransportState::paused;
            break;
        case Type::stop:
            releaseEverything();
            transport = TransportState::stopped;
            wrapped = false;
            locate (0);
            break;
        case Type::seek:
            releaseEverything();
            wrapped = false;
            locate (static_cast<double> (std::max<Tick> (0, c.tick)));
            break;
        case Type::noteOn:
        {
            if (c.pitch < 0 || c.pitch > 127) break;
            liveNoteOff (c.pitch);
            const int index = channelIndex (c.channel);
            if (index < 0) break;
            auto& channel = plan->channels[static_cast<std::size_t> (index)];
            auto& n = live[static_cast<std::size_t> (c.pitch)];
            n = { ++noteCounter, c.channel, true, false, 0, clock, c.velocity };
            if (transport == TransportState::playing && recording.load (std::memory_order_relaxed))
            {
                n.record = true;
                n.start = static_cast<Tick> (currentTick());
            }
            channel.runtime->noteOn (channel.settings, c.pitch, c.velocity, n.noteId);
            break;
        }
        case Type::noteOff:
            if (c.pitch >= 0 && c.pitch <= 127) liveNoteOff (c.pitch);
            break;
        case Type::allNotesOff:
            releaseEverything();
            break;
        case Type::wheels:
            if (const int index = channelIndex (c.channel); index >= 0) { auto& channel = plan->channels[static_cast<std::size_t> (index)]; channel.runtime->wheels (channel.settings, c.velocity, c.modulation); }
            break;
    }
}

void Engine::trigger (const PlanEvent& e) noexcept
{
    if (e.probability < 1.0f)
    {
        rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
        if (static_cast<float> (rng >> 8) / 16777216.0f >= e.probability) return;
    }
    if (numActive == static_cast<int> (active.size())) return;   // never start a note we could not end
    auto& channel = plan->channels[static_cast<std::size_t> (e.channel)];
    const auto id = ++noteCounter;
    channel.runtime->noteOn (channel.settings, e.pitch, e.velocity, id, e.step);
    const auto samples = std::max<std::int64_t> (1, std::llround (static_cast<double> (e.length) / tps));
    active[static_cast<std::size_t> (numActive++)] = { id, channel.settings.id, e.channel, clock + samples };
}

void Engine::click (bool accent) noexcept { clickVoice = { 0.0, accent ? 1760.0 : 1174.7, 0.35f }; }

void Engine::advanceCountIn (int& segment) noexcept
{
    const auto sig = plan->timeSignature;
    const auto beatAt = [&] (int beat) { return static_cast<std::int64_t> (std::ceil (static_cast<double> (beat * sig.beatTicks()) / tps - kSampleEpsilon)); };
    if (countInSamples >= beatAt (countInBeat))
    {
        if (countInBeat == sig.numerator) { transport = TransportState::playing; return; }
        click (countInBeat == 0);
        ++countInBeat;
    }
    segment = static_cast<int> (std::min<std::int64_t> (segment, beatAt (countInBeat) - countInSamples));
}

void Engine::advanceSequencer (int& segment) noexcept
{
    const auto& events = plan->events;
    const Tick beat = plan->timeSignature.beatTicks();
    const bool clicks = metronome.load (std::memory_order_relaxed);

    for (;;)
    {
        // Everything up to and including `due` starts on this very sample.
        const Tick due = static_cast<Tick> (std::floor (anchorTick + (static_cast<double> (samplesSinceAnchor) + kSampleEpsilon) * tps));
        // Inside the loop region playback turns at its end; past it, at the end of the song.
        const bool loop = looping.load (std::memory_order_relaxed);
        // A recording runs on past the end of the song, unless it fills a loop region.
        const bool inLoop = loop && nextTick <= plan->loopEnd;
        const bool open = capturing.load (std::memory_order_relaxed) && ! (inLoop && plan->hasLoopRegion);
        const Tick boundary = open ? Tick { 1 } << 48 : inLoop ? plan->loopEnd : plan->length;
        const Tick last = std::min (due, boundary - 1);
        auto next = std::lower_bound (events.begin(), events.end(), nextTick, [] (const PlanEvent& e, Tick t) { return e.start < t; });
        for (; next != events.end() && next->start <= last; ++next) trigger (*next);
        if (clicks)
            if (const Tick b = ceilTo (nextTick, beat); b <= last) click (b % plan->timeSignature.barTicks() == 0);

        if (due >= boundary)
        {
            if (! loop)
            {
                transport = TransportState::stopped;     // tails ring out; pending note-offs still run
                atEnd = true;
                wrapped = false;
                endTick = boundary;
                samplesSinceEnd = 0;
                locate (0);
                return;
            }
            // Usually a fraction of a tick; more if the music got shorter mid-play.
            const double over = std::fmod (std::max (0.0, currentTick() - static_cast<double> (boundary)), static_cast<double> (plan->loopEnd - plan->loopStart));
            anchorTick = static_cast<double> (plan->loopStart) + over;
            wrapped = true;
            samplesSinceAnchor = 0;
            nextTick = over < tps ? plan->loopStart : static_cast<Tick> (std::ceil (anchorTick));
            ++loops;
            continue;
        }

        nextTick = std::max (nextTick, due + 1);
        Tick upcoming = boundary;
        if (next != events.end()) upcoming = std::min (upcoming, next->start);
        if (clicks) upcoming = std::min (upcoming, ceilTo (nextTick, beat));
        if (const auto edge = std::lower_bound (plan->edges.begin(), plan->edges.end(), nextTick); edge != plan->edges.end()) upcoming = std::min (upcoming, *edge);
        segment = static_cast<int> (std::clamp<std::int64_t> (samplesUntil (upcoming), 1, segment));
        return;
    }
}

void Engine::applyAutomation (int n) noexcept
{
    // The middle of the last sample: a jump on the next one is not anticipated.
    const bool moves = atEnd || transport == TransportState::playing;
    const double now = (atEnd ? static_cast<double> (endTick) + static_cast<double> (samplesSinceEnd) * tps : currentTick()) + (moves ? (n - 0.5) * tps : 0.0);
    if (atEnd) samplesSinceEnd += n;
    for (auto& a : plan->automation)
    {
        double tick = now - (moves ? a.delay * tps : 0.0);
        if (wrapped && tick < static_cast<double> (plan->loopStart)) tick += static_cast<double> (plan->loopEnd - plan->loopStart);   // still the end of the last pass
        if (atEnd) tick = std::min (tick, static_cast<double> (endTick) - 0.001);
        const auto position = laneValue (a.lane, std::max (0.0, tick));
        if (a.to != nullptr) *a.to = position ? a.scale.value (*position) : a.own;
        if (a.plugin == nullptr) continue;
        const bool held = a.hold->active.load (std::memory_order_relaxed);
        if (position)
        {
            const float before = a.plugin->parameter (a.parameter);
            if (! held) { a.hold->own = before; a.hold->active.store (true, std::memory_order_relaxed); }
            if (before != *position) a.plugin->setParameter (a.parameter, *position);
        }
        else if (held)
        {
            a.plugin->setParameter (a.parameter, a.hold->own);
            a.hold->active.store (false, std::memory_order_relaxed);
        }
    }
}

void Engine::renderSegment (float* left, float* right, int n, const float* const* inputs, int numInputs, int inputOffset) noexcept
{
    std::fill (left, left + n, 0.0f);
    std::fill (right, right + n, 0.0f);
    if (plan != nullptr)
    {
        applyAutomation (n);
        PlayInfo play;
        play.bpm = bpm;
        play.ticks = currentTick();
        play.samples = std::llround (play.ticks / tps);
        play.playing = transport == TransportState::playing;
        play.recording = play.playing && recording.load (std::memory_order_relaxed);
        play.looping = looping.load (std::memory_order_relaxed);
        play.timeSignature = plan->timeSignature;
        play.loopStart = plan->loopStart;
        play.loopEnd = plan->loopEnd;
        for (std::size_t c = 0; c < plan->channels.size(); ++c)
        {
            std::array<float, kMaxSegment> l {}, r {};
            const auto& channel = plan->channels[c];
            const bool sounding = channel.runtime->render (channel.settings, play, sampleRate, l.data(), r.data(), n);
            for (auto& e : plan->mixer.channelEdges[c]) e.runtime->add (l.data(), r.data(), ! sounding, e.gain, e.delay, sampleRate, e.toLeft, e.toRight, n);
        }
        for (auto& t : plan->audio)
        {
            std::array<float, kMaxSegment> l, r;
            const bool sounding = t.runtime->render (t, play.playing, play.ticks, tps, inputs, numInputs, inputOffset, sampleRate, l.data(), r.data(), n);
            for (auto& e : t.edges) e.runtime->add (l.data(), r.data(), ! sounding, e.gain, e.delay, sampleRate, e.toLeft, e.toRight, n);
        }
        for (auto& e : plan->mixer.cuts) e.runtime->settle (sampleRate, e.toLeft, e.toRight, n);
        for (auto& t : plan->mixer.tracks) processTrack (t, play, sampleRate, n);
        std::copy_n (plan->mixer.master->postLeft.begin(), n, left);
        std::copy_n (plan->mixer.master->postRight.begin(), n, right);
    }
    const auto clickDecay = static_cast<float> (std::exp (-1.0 / (0.012 * sampleRate)));
    float maxLeft = 0, maxRight = 0;
    auto index = scopeIndex.load (std::memory_order_relaxed);

    for (int i = 0; i < n; ++i)
    {
        float beep = 0;
        if (clickVoice.level > 1.0e-4f)
        {
            beep = static_cast<float> (std::sin (clickVoice.phase * 2.0 * std::numbers::pi)) * clickVoice.level;
            clickVoice.phase += clickVoice.frequency / sampleRate;
            clickVoice.level *= clickDecay;
        }
        left[i] += beep;
        right[i] += beep;
        maxLeft = std::max (maxLeft, std::abs (left[i]));
        maxRight = std::max (maxRight, std::abs (right[i]));
        scope[index++ % scopeSize].store (0.5f * (left[i] + right[i]), std::memory_order_relaxed);
    }
    scopeIndex.store (index, std::memory_order_release);
    if (maxLeft > peakLeft.load (std::memory_order_relaxed)) peakLeft.store (maxLeft, std::memory_order_relaxed);
    if (maxRight > peakRight.load (std::memory_order_relaxed)) peakRight.store (maxRight, std::memory_order_relaxed);
}

void Engine::process (float* const* outputs, int numChannels, int numSamples, const float* const* inputs, int numInputs) noexcept
{
    for (int c = 0; inputs != nullptr && c < std::min (numInputs, maxMeteredInputs); ++c)
    {
        if (inputs[c] == nullptr) continue;
        float peak = 0;
        for (int i = 0; i < numSamples; ++i) peak = std::max (peak, std::abs (inputs[c][i]));
        auto& held = inputPeaks[static_cast<std::size_t> (c)];
        if (peak > held.load (std::memory_order_relaxed)) held.store (peak, std::memory_order_relaxed);
    }
    acceptPlan();
    if (plan != nullptr)
    {
        EngineCommand c;
        while (commands.pop (c)) handle (c);
    }

    for (int position = 0; position < numSamples;)
    {
        int segment = std::min (kMaxSegment, numSamples - position);

        // Note-offs come first, so a repeated note on the same sample is released before it restarts.
        for (int i = 0; i < numActive;)
        {
            auto& n = active[static_cast<std::size_t> (i)];
            if (n.offSample <= clock)
            {
                auto& channel = plan->channels[static_cast<std::size_t> (n.channel)];
                channel.runtime->noteOff (channel.settings, n.noteId);
                n = active[static_cast<std::size_t> (--numActive)];
            }
            else ++i;
        }
        if (plan != nullptr)
        {
            if (transport == TransportState::countIn) advanceCountIn (segment);
            if (transport == TransportState::playing) advanceSequencer (segment);
        }
        for (int i = 0; i < numActive; ++i)
            segment = static_cast<int> (std::min<std::int64_t> (segment, active[static_cast<std::size_t> (i)].offSample - clock));

        std::array<float, kMaxSegment> left, right;
        if (sink != nullptr && transport == TransportState::playing && recording.load (std::memory_order_relaxed))
            sink->capture (inputs, numInputs, position, segment, currentTick(), tps);
        renderSegment (left.data(), right.data(), segment, inputs, numInputs, position);
        for (int c = 0; c < numChannels; ++c)
        {
            if (outputs[c] == nullptr) continue;
            for (int i = 0; i < segment; ++i)
            {
                const auto k = static_cast<std::size_t> (i);
                outputs[c][position + i] = numChannels == 1 ? 0.5f * (left[k] + right[k]) : c == 0 ? left[k] : c == 1 ? right[k] : 0.0f;
            }
        }
        position += segment;
        clock += segment;
        if (transport == TransportState::playing) samplesSinceAnchor += segment;
        if (transport == TransportState::countIn) countInSamples += segment;
    }

    int voices = 0;
    if (plan != nullptr) for (auto& c : plan->channels) voices += c.runtime->activeVoices();
    publicVoices.store (voices, std::memory_order_relaxed);
    publicState.store (transport, std::memory_order_relaxed);
    publicPosition.store (currentTick(), std::memory_order_relaxed);
    publicLoops.store (loops, std::memory_order_relaxed);
}

void Engine::readScope (float* destination) const noexcept
{
    const auto end = scopeIndex.load (std::memory_order_acquire);
    for (std::uint32_t i = 0; i < scopeSize; ++i)
        destination[i] = scope[(end + i) % scopeSize].load (std::memory_order_relaxed);
}
} // namespace son
