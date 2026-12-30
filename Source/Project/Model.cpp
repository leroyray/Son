#include "Model.h"
#include "../Mixer/MixerOps.h"

namespace son
{
Id addChannel (Project& p, ChannelType type, std::string name, std::string source)
{
    Channel c;
    c.id = p.nextId++;
    c.name = std::move (name);
    c.type = type;
    c.colour = static_cast<int> (p.channels.size()) % 6;
    c.sampler.source = std::move (source);
    p.channels.emplace_back (std::move (c));
    return p.channels.back()->id;
}

Id addPattern (Project& p, std::string name)
{
    Pattern pattern;
    pattern.id = p.nextId++;
    pattern.name = name.empty() ? "Pattern " + std::to_string (p.patterns.size() + 1) : std::move (name);
    pattern.colour = static_cast<int> (p.patterns.size()) % 6;
    p.patterns.emplace_back (std::move (pattern));
    return p.patterns.back()->id;
}

Id clonePattern (Project& p, Id source)
{
    const auto* original = p.findPattern (source);
    if (original == nullptr) return 0;
    auto copy = *original;
    copy.id = p.nextId++;
    copy.name += " copy";
    const auto id = copy.id;
    const auto at = std::find_if (p.patterns.begin(), p.patterns.end(), [&] (auto& x) { return x->id == source; });
    p.patterns.insert (at + 1, Cow<Pattern> (std::move (copy)));
    return id;
}

Id cloneChannel (Project& p, Id source)
{
    const auto* original = p.findChannel (source);
    if (original == nullptr) return 0;
    auto copy = *original;
    copy.id = p.nextId++;
    copy.name += " 2";
    const auto id = copy.id;
    const auto at = std::find_if (p.channels.begin(), p.channels.end(), [&] (auto& x) { return x->id == source; });
    p.channels.insert (at + 1, Cow<Channel> (std::move (copy)));
    for (auto& pattern : p.patterns)
        if (const auto it = pattern->parts.find (source); it != pattern->parts.end())
        {
            auto part = it->second;
            pattern.write().parts[id] = std::move (part);
        }
    return id;
}

void removeChannel (Project& p, Id id)
{
    std::erase_if (p.channels, [=] (auto& c) { return c->id == id; });
    for (auto& pattern : p.patterns)
        if (pattern->parts.contains (id)) pattern.write().parts.erase (id);
}

void removePattern (Project& p, Id id)
{
    if (p.patterns.size() <= 1) return;
    std::erase_if (p.patterns, [=] (auto& x) { return x->id == id; });
    std::erase_if (p.clips.write(), [=] (auto& c) { return c.pattern == id; });
}

Id addTrack (Project& p, std::string name)
{
    Track t;
    t.id = p.nextId++;
    t.name = name.empty() ? "Track " + std::to_string (p.tracks.size() + 1) : std::move (name);
    t.colour = static_cast<int> (p.tracks.size()) % 6;
    p.tracks.push_back (std::move (t));
    return p.tracks.back().id;
}

void removeTrack (Project& p, Id id)
{
    if (p.tracks.size() <= 1) return;
    std::erase_if (p.tracks, [=] (auto& t) { return t.id == id; });
    std::erase_if (p.clips.write(), [=] (auto& c) { return c.track == id; });
}

void moveTrack (Project& p, Id id, int newIndex)
{
    const auto it = std::find_if (p.tracks.begin(), p.tracks.end(), [=] (auto& t) { return t.id == id; });
    if (it == p.tracks.end()) return;
    auto moved = *it;
    p.tracks.erase (it);
    p.tracks.insert (p.tracks.begin() + std::clamp (newIndex, 0, static_cast<int> (p.tracks.size())), std::move (moved));
}

Tick audioTicks (double seconds, double bpm) { return std::max<Tick> (1, static_cast<Tick> (std::ceil (secondsToTicks (seconds, bpm) - 1.0e-6))); }

void setStretch (AudioRegion& a, double stretch)
{
    stretch = std::clamp (stretch, kMinStretch, kMaxStretch);
    const double by = stretch / a.stretch;
    for (auto* t : { &a.fileSeconds, &a.offset, &a.seconds, &a.fadeIn, &a.fadeOut }) *t *= by;
    for (auto& t : a.takes) t.at *= by;
    a.stretch = stretch;
}

void addSound (Project& p, const std::string& source)
{
    if (! source.empty() && p.findSound (source) == nullptr) p.sounds.push_back ({ p.nextId++, source });
}

void moveSound (Project& p, const std::string& from, const std::string& to)
{
    const auto* found = p.findSound (from);
    if (found == nullptr || from == to) return;
    const auto moved = *found;
    const auto* there = p.findSound (to);
    if (there == nullptr) { p.editSound (moved.id)->source = to; return; }
    if (moved.routed && ! there->routed) { auto* s = p.editSound (there->id); s->routed = true; s->mixerTrack = moved.mixerTrack; }
    std::erase_if (p.sounds, [&] (auto& s) { return s.id == moved.id; });
}

void removeSound (Project& p, Id id)
{
    const auto* found = p.findSound (id);
    if (found == nullptr) return;
    std::erase_if (p.clips.write(), [source = found->source] (auto& c) { return c.audio.source == source; });
    std::erase_if (p.sounds, [=] (auto& s) { return s.id == id; });
}

void applyTempo (Clip& c, double bpm)
{
    if (c.audio.sourceBpm > 0) setStretch (c.audio, c.audio.sourceBpm / bpm);
    c.length = audioTicks (c.audio.seconds, bpm);
}

void setTempo (Project& p, double bpm)
{
    p.bpm = std::clamp (bpm, kMinBpm, kMaxBpm);
    if (std::any_of (p.clips->begin(), p.clips->end(), [] (auto& c) { return c.isAudio(); }))
        for (auto& c : p.clips.write()) if (c.isAudio()) applyTempo (c, p.bpm);
}

Tick songLength (const Project& p)
{
    Tick end = 1;
    for (auto& c : *p.clips) end = std::max (end, c.end());
    return ceilTo (end, p.timeSignature.barTicks());
}

void moveChannel (Project& p, Id id, int newIndex)
{
    const auto it = std::find_if (p.channels.begin(), p.channels.end(), [=] (auto& c) { return c->id == id; });
    if (it == p.channels.end()) return;
    auto moved = *it;
    p.channels.erase (it);
    p.channels.insert (p.channels.begin() + std::clamp (newIndex, 0, static_cast<int> (p.channels.size())), std::move (moved));
}

void setStepCount (Pattern& p, int count)
{
    p.stepCount = std::clamp (count, 1, kMaxSteps);
    // Parts only ever grow, so shortening and re-extending a pattern loses nothing.
    for (auto& [id, part] : p.parts)
        if (static_cast<int> (part.steps.size()) < p.stepCount) part.steps.resize (static_cast<std::size_t> (p.stepCount));
}

int stepCountToReach (int count, int step, int unit) noexcept
{
    if (step < count) return count;
    unit = std::max (1, unit);
    return std::min (kMaxSteps, count + ((step - count) / unit + 1) * unit);
}

void fillSteps (ChannelPart& part, int stepCount, int every)
{
    if (every < 1) return;
    for (int i = 0; i < std::min (stepCount, static_cast<int> (part.steps.size())); i += every)
        part.steps[static_cast<std::size_t> (i)].on = true;
}

void convertStepsToNotes (ChannelPart& part, int stepCount)
{
    if (part.usesNotes) return;
    part.notes.clear();
    for (int i = 0; i < std::min (stepCount, static_cast<int> (part.steps.size())); ++i)
        if (const auto& s = part.steps[static_cast<std::size_t> (i)]; s.on)
            part.notes.push_back ({ i * kStepTicks, kStepTicks, std::clamp (kMiddleC + s.pitchOffset, 0, 127), s.velocity, s.probability, false });
    part.usesNotes = true;
}

Tick patternLength (const Pattern& p, TimeSignature sig)
{
    Tick length = p.stepCount * kStepTicks;
    for (auto& [id, part] : p.parts)
        if (part.usesNotes)
            for (auto& n : part.notes)
                if (n.end() > length) length = ceilTo (n.end(), sig.barTicks());
    return length;
}

Project makeDefaultProject()
{
    Project p;
    for (auto [name, source] : { std::pair { "Kick", "builtin:kick" }, { "Snare", "builtin:snare" }, { "Clap", "builtin:clap" },
                                 { "Hat", "builtin:hat" }, { "Open Hat", "builtin:openhat" }, { "808", "builtin:808" } })
        addChannel (p, ChannelType::sampler, name, source);

    auto* bass = p.editChannel (addChannel (p, ChannelType::synth, "Bass"));
    ClassicSynth deep;
    deep.wave2 = 0;                 // a sine, an octave down
    deep.osc2Semitones = -12.0f;
    deep.osc2Cents = 0.0f;
    deep.oscMix = 0.5f;
    deep.cutoffHz = 420.0f;
    bass->synth = deep.upgrade();
    bass->synth.preset = "Bass";
    bass->volume = 0.6f;
    auto* lead = p.editChannel (addChannel (p, ChannelType::synth, "Lead"));
    lead->synth = ClassicSynth {}.upgrade();
    lead->synth.preset = "Lead";
    lead->volume = 0.4f;
    // The master stands at 0 dB, so the headroom for a full beat is here.
    for (auto& c : p.channels) c.write().volume *= 0.8f;
    addPattern (p);
    for (int i = 0; i < kDefaultTracks; ++i) addTrack (p);
    for (int i = 0; i < kDefaultInserts; ++i) addMixerTrack (p);        // nothing goes to them until the user says so
    return p;
}
} // namespace son
