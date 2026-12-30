#include "RenderPlan.h"
#include "../Mixer/MixerOps.h"
#include <cmath>

namespace son
{
Tick swungStepStart (int step, float swing) noexcept
{
    const Tick delay = step % 2 == 1 ? std::llround (std::clamp (swing, 0.0f, 1.0f) * static_cast<float> (kStepTicks) * 0.5f) : 0;
    return step * kStepTicks + delay;
}

std::vector<PlanEvent> patternEvents (const Project& project, const Pattern& pattern)
{
    std::vector<PlanEvent> events;
    for (int index = 0; index < static_cast<int> (project.channels.size()); ++index)
    {
        const auto it = pattern.parts.find (project.channels[static_cast<std::size_t> (index)]->id);
        if (it == pattern.parts.end()) continue;
        const auto& part = it->second;
        if (part.usesNotes)
        {
            for (auto& n : part.notes)
                if (! n.muted) events.push_back ({ n.start, n.length, index, n.pitch, n.velocity, n.probability });
        }
        else
        {
            for (int i = 0; i < std::min (pattern.stepCount, static_cast<int> (part.steps.size())); ++i)
                if (const auto& s = part.steps[static_cast<std::size_t> (i)]; s.on)
                    events.push_back ({ swungStepStart (i, project.swing), kStepTicks, index,
                                        std::clamp (kMiddleC + s.pitchOffset, 0, 127), s.velocity, s.probability, true });
        }
    }
    return events;
}

void PlanBuilder::prepareSynth (SynthParts& s, const SynthParams& p, const SampleLookup& lookup)
{
    if (s.engine == nullptr || s.engine->sampleRate() != sampleRate) { s.engine = std::make_shared<SynthEngine> (sampleRate); s.fx = {}; }
    // Once made, an effect stays, so that it can fade out.
    for (std::size_t i = 0; i < s.fx.size(); ++i)
        if (s.fx[i] == nullptr && p.on (fxLayout (static_cast<Fx> (i)).on())) s.fx[i] = makeSynthEffect (static_cast<Fx> (i), sampleRate);
    auto sample = lookup && ! p.sample.empty() ? lookup (p.sample) : nullptr;     // null until it has loaded
    if (s.tables != nullptr && s.tables->sample == sample && s.waves == p.waves && s.noise == p.noise && s.shapes == p.shapes) return;
    const auto old = s.tables;
    auto waves = old != nullptr ? old->waves : std::array<WavetablePtr, kSynthOscs> {};
    for (std::size_t i = 0; i < waves.size(); ++i) if (old == nullptr || ! (s.waves[i] == p.waves[i])) waves[i] = loadWavetable (p.waves[i]);
    s.tables = std::make_shared<const SynthTables> (SynthTables { waves, subWaves(), old != nullptr && s.noise == p.noise ? old->noise : builtInNoise (p.noise), ShapeTables (*p.shapes), std::move (sample) });
    s.waves = p.waves;
    s.noise = p.noise;
    s.shapes = p.shapes;
}

std::unique_ptr<RenderPlan> PlanBuilder::prepare (const Project& project, const SampleLookup& lookup)
{
    auto plan = std::make_unique<RenderPlan>();
    plan->bpm = std::clamp (project.bpm, kMinBpm, kMaxBpm);
    plan->timeSignature = project.timeSignature;
    plan->mixer = mixer.build (project, sampleRate);
    const auto heard = audibility (project);
    const auto trackOpen = [&] (Id id)
    {
        for (std::size_t i = 0; i < project.mixer.size(); ++i) if (project.mixer[i]->id == id) return static_cast<bool> (heard.sources[i]);
        return true;
    };
    const bool anySolo = std::any_of (project.channels.begin(), project.channels.end(), [] (auto& c) { return c->solo; });

    std::unordered_map<Id, std::shared_ptr<ChannelRuntime>> kept;
    std::unordered_map<Id, SynthParts> keptSynths;
    for (auto& channel : project.channels)
    {
        auto& runtime = kept[channel->id] = runtimes[channel->id];
        if (runtime == nullptr) runtime = std::make_shared<ChannelRuntime>();

        PlanChannel pc;
        pc.runtime = runtime;
        pc.settings.id = channel->id;
        pc.settings.type = channel->type;
        if (channel->type == ChannelType::synth)
        {
            auto& parts = keptSynths[channel->id] = std::move (synths[channel->id]);
            prepareSynth (parts, channel->synth, lookup);
            pc.settings.synth = channel->synth;
            pc.settings.engine = parts.engine;
            pc.settings.tables = parts.tables;
            pc.settings.fx = parts.fx;
        }
        pc.settings.sampler = channel->sampler;
        if (channel->type == ChannelType::sampler && lookup) pc.settings.sample = lookup (channel->sampler.source);
        // Until the stretched version is ready the sample plays at its own length.
        if (pc.settings.sample != nullptr && channel->sampler.stretches() && stretched)
            if (auto done = stretched (pc.settings.sample, channel->sampler.time, 0.0)) pc.settings.sample = std::move (done);
        if (channel->type == ChannelType::plugin && mixer.plugins) pc.settings.plugin = mixer.plugins (channel->id);
        pc.settings.volume = channel->volume;
        pc.settings.pan = channel->pan;
        pc.settings.open = ! channel->mute && (! anySolo || channel->solo) && trackOpen (channel->mixerTrack);
        plan->channels.push_back (std::move (pc));
    }
    runtimes = std::move (kept);
    synths = std::move (keptSynths);

    // Tracks stay in the plan until their route has faded, so a deleted clip ends cleanly.
    std::unordered_map<Id, std::shared_ptr<AudioTrackRuntime>> keptAudio;
    for (std::size_t i = 0; i < plan->mixer.clipEdges.size(); ++i)
    {
        if (plan->mixer.clipEdges[i].empty()) continue;
        const auto id = i < project.tracks.size() ? project.tracks[i].id : project.sounds[i - project.tracks.size()].id;
        auto& runtime = keptAudio[id] = audioRuntimes[id];
        if (runtime == nullptr) runtime = std::make_shared<AudioTrackRuntime>();
        PlanAudioTrack t { id, runtime, {}, std::move (plan->mixer.clipEdges[i]), {} };
        if (const auto m = monitors.find (id); m != monitors.end()) t.monitor = m->second;
        plan->audio.push_back (std::move (t));
    }
    audioRuntimes = std::move (keptAudio);
    return plan;
}

ClipAudio audioOf (const AudioRegion& a, const SampleLookup& lookup, const StretchLookup& stretched)
{
    const auto file = lookup ? lookup (a.source) : nullptr;
    if (file == nullptr) return {};
    if (a.stretch == 1.0 && a.semitones == 0.0) return { file, file->sampleRate, true };
    if (const auto done = stretched ? stretched (file, a.stretch, a.semitones) : nullptr) return { done, done->sampleRate, true };
    return { file, file->sampleRate / a.stretch, false };
}

void PlanBuilder::setMonitors (std::map<Id, InputPair> m)
{
    monitors = std::move (m);
    mixer.monitored.clear();
    for (auto& [id, inputs] : monitors) mixer.monitored.insert (id);
}

void finishPlan (RenderPlan& plan)
{
    std::stable_sort (plan.events.begin(), plan.events.end(), [] (auto& a, auto& b) { return a.start < b.start; });
    plan.edges.clear();
    for (auto& t : plan.audio)
    {
        std::stable_sort (t.clips.begin(), t.clips.end(), [] (auto& a, auto& b) { return a.from < b.from; });
        for (auto& c : t.clips) { plan.edges.push_back (c.from); plan.edges.push_back (c.to); }
    }
    constexpr std::size_t most = 50000;             // a very short loop in a very long song jumps too often to matter
    for (auto& a : plan.automation)
        for (auto& s : a.lane)
        {
            plan.edges.push_back (s.from + a.delayTicks);
            const Tick loop = s.curve->loop;
            for (const Tick jump : curveJumps (*s.curve))
                for (Tick at = s.origin + jump; at < s.to && plan.edges.size() < most; at += loop)
                {
                    if (at > s.from) plan.edges.push_back (at + a.delayTicks);
                    if (loop <= 0) break;
                }
        }
    std::sort (plan.edges.begin(), plan.edges.end());
    plan.edges.erase (std::unique (plan.edges.begin(), plan.edges.end()), plan.edges.end());
}

void PlanBuilder::automate (const Project& project, RenderPlan& plan)
{
    for (auto& [target, memory] : holds) memory.leaving = true;
    const double tps = ticksPerSample (plan.bpm, sampleRate);
    for (auto& [target, lane] : lanes)
    {
        const auto info = findTarget (project, target, mixer.plugins);
        if (! info) continue;
        PlanAutomation a;
        a.lane = lane;
        a.scale = ParamScale (info->range);
        a.own = info->value;
        const auto& key = target.param;
        bool found = false;
        const auto aim = [&] (float& value, int delay, bool& flag) { a.to = &value; a.delay = delay; flag = found = true; };
        for (auto& c : plan.channels)
        {
            auto& s = c.settings;
            if (target.owner == kMasterId || s.id != target.owner) continue;
            const int late = s.type == ChannelType::plugin && s.plugin != nullptr ? s.plugin->latency() : 0;
            if (key == "volume") aim (s.volume, late, s.automated);
            else if (key == "pan") aim (s.pan, late, s.automated);
            else if (auto* field = s.type == ChannelType::sampler ? samplerField (s.sampler, key) : synthField (s.synth, key)) aim (*field, 0, s.automated);
            else found = info->plugin != nullptr;
        }
        for (auto& t : plan.mixer.tracks)
        {
            if (t.id == target.owner && project.findMixerTrack (t.id) != nullptr)
            {
                if (key == "volume") aim (t.volume, t.leaves, t.automated);
                else if (key == "pan") aim (t.pan, t.leaves, t.automated);
                else if (key == "width") aim (t.width, t.leaves, t.automated);
                else for (auto& e : t.edges)
                    if (e.isSend && key == "send:" + std::to_string (e.sendTo))
                        for (auto& to : plan.mixer.tracks) if (to.id == e.sendTo) aim (e.gain, to.arrives, e.automated);
            }
            for (auto& s : t.slots)
            {
                if (s.leaving || s.settings.id != target.owner) continue;
                if (info->plugin != nullptr) { found = true; a.delay = s.delay; continue; }
                if (key == "mix") aim (s.settings.mix, s.delay + s.runtime->latency(), s.automated);
                const auto& params = effectInfo (s.settings.type).params;
                for (std::size_t i = 0; i < params.size(); ++i) if (key == params[i].key) aim (s.settings.values[i], s.delay, s.automated);
            }
        }
        if (! found) continue;
        a.delayTicks = static_cast<Tick> (std::ceil (a.delay * tps));
        if (info->plugin != nullptr)
        {
            auto& memory = holds[target];
            if (memory.hold == nullptr || memory.plugin.lock() != info->plugin) memory = { info->plugin, info->parameter, std::make_shared<PluginHold>() };
            memory.leaving = false;
            a.plugin = info->plugin;
            a.parameter = info->parameter;
            a.hold = memory.hold;
        }
        plan.automation.push_back (std::move (a));
    }
    // Plugins that automation has let go of get their own settings back. An empty lane does that.
    std::erase_if (holds, [&] (auto& entry)
    {
        auto& memory = entry.second;
        const auto plugin = memory.plugin.lock();
        if (! memory.leaving) return false;
        if (plugin == nullptr) return true;
        PlanAutomation a;
        a.plugin = plugin;
        a.parameter = memory.parameter;
        a.hold = memory.hold;
        plan.automation.push_back (std::move (a));
        return ! memory.hold->active;
    });
}

std::unique_ptr<RenderPlan> PlanBuilder::build (const Project& project, Id patternId, const SampleLookup& lookup)
{
    auto plan = prepare (project, lookup);
    lanes.clear();
    automate (project, *plan);
    if (const auto* pattern = project.findPattern (patternId))
    {
        plan->length = patternLength (*pattern, project.timeSignature);
        plan->events = patternEvents (project, *pattern);
        finishPlan (*plan);
    }
    plan->loopEnd = plan->length;
    return plan;
}

std::unique_ptr<RenderPlan> PlanBuilder::buildSong (const Project& project, const SampleLookup& lookup)
{
    auto plan = prepare (project, lookup);
    plan->length = std::max (songLength (project), project.loopEnd);
    plan->hasLoopRegion = project.hasLoop();
    plan->loopStart = project.hasLoop() ? project.loopStart : 0;
    plan->loopEnd = project.hasLoop() ? project.loopEnd : plan->length;

    struct Source { std::vector<PlanEvent> events; Tick length; };
    std::unordered_map<Id, Source> sources;
    for (auto& p : project.patterns) sources[p->id] = { patternEvents (project, *p), patternLength (*p, project.timeSignature) };
    const bool anySolo = std::any_of (project.tracks.begin(), project.tracks.end(), [] (auto& t) { return t.solo; });
    const auto heard = audibility (project);
    const auto routeOpen = [&] (Id id)
    {
        for (std::size_t i = 0; i < project.mixer.size(); ++i) if (project.mixer[i]->id == id) return static_cast<bool> (heard.sources[i]);
        return true;
    };

    for (auto& clip : *project.clips)
    {
        const auto* track = project.findTrack (clip.track);
        if (clip.muted || track == nullptr || track->mute || (anySolo && ! track->solo)) continue;
        if (clip.isAudio())
        {
            const auto* sound = project.findSound (clip.audio.source);
            const bool routed = sound != nullptr && sound->routed;
            const auto lane = routed ? sound->id : clip.track;
            const auto target = std::find_if (plan->audio.begin(), plan->audio.end(), [&] (auto& t) { return t.id == lane; });
            const auto& a = clip.audio;
            const auto audio = audioOf (a, lookup, stretched);
            if (target == plan->audio.end() || audio.sample == nullptr) continue;
            PlanAudioClip c;
            c.id = clip.id;
            c.sample = audio.sample;
            c.origin = c.from = clip.start;
            c.length = clip.length;
            c.to = clip.end();
            c.step = audio.framesPerSecond / sampleRate;
            c.offset = a.offset * audio.framesPerSecond;
            if (std::abs (c.step - 1.0) > 1.0e-9)
            {
                if (sincs.size() > 64) sincs.clear();           // tempo changes make new ones
                auto& table = sincs[c.step];
                if (table == nullptr) table = std::make_shared<SincTable> (c.step);
                c.sinc = table;
            }
            else c.step = 1.0;
            c.fadeIn = a.fadeIn * sampleRate;
            c.fadeOut = a.fadeOut * sampleRate;
            c.gain = routeOpen (routed ? sound->mixerTrack : track->mixerTrack) ? a.gain : 0.0f;
            c.reversed = a.reversed;
            target->clips.push_back (std::move (c));
            continue;
        }
        const auto source = sources.find (clip.pattern);
        if (source == sources.end()) continue;
        const Tick length = source->second.length;
        for (Tick origin = clip.start - clip.offset % length; origin < clip.end(); origin += length)
            for (auto e : source->second.events)
            {
                e.start += origin;
                if (e.start < clip.start || e.start >= clip.end()) continue;
                e.length = std::min (e.length, clip.end() - e.start);      // held notes end with the clip
                plan->events.push_back (e);
            }
    }
    lanes = automationLanes (project);
    automate (project, *plan);
    finishPlan (*plan);
    return plan;
}

float PlanBuilder::takePeak (Id channel)
{
    const auto it = runtimes.find (channel);
    return it == runtimes.end() || it->second == nullptr ? 0.0f : it->second->peak.exchange (0.0f, std::memory_order_relaxed);
}
} // namespace son
