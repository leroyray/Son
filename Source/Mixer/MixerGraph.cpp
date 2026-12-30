#include "MixerGraph.h"
#include "MixerOps.h"
#include <cmath>

namespace son
{
namespace
{
constexpr double kFadeSeconds = 0.005;
constexpr int kMaxAge = 200;                    // plans something may linger for if no audio is running
float glide (double seconds, double rate, int n) noexcept { return static_cast<float> (1.0 - std::exp (-n / (seconds * rate))); }

/** A plugin, seen as one more effect. */
class PluginEffect final : public EffectProcessor
{
public:
    explicit PluginEffect (std::shared_ptr<PluginInstance> p) : plugin (std::move (p)) {}
    void process (const GlidingValues&, const PlayInfo& info, const float* keyLeft, const float* keyRight, float* left, float* right, int n) noexcept override
    {
        plugin->process (info, keyLeft, keyRight, left, right, n);
    }
    [[nodiscard]] int latency() const noexcept override { return plugin->latency(); }

private:
    std::shared_ptr<PluginInstance> plugin;
};
}

// ---- Audio thread -----------------------------------------------------------

void EdgeRuntime::add (const float* left, const float* right, bool silent, float target, int delay, double rate, float* toLeft, float* toRight, int n, bool automated) noexcept
{
    constexpr std::uint32_t mask = 16383;
    constexpr int fadeLength = 256;
    delay = std::clamp (delay, 0, longestDelay);
    if (! primed) { primed = true; gain.now = fadeIn ? 0.0f : target; delayNow = delayNext = delay; }
    silentFor = silent ? std::min (silentFor + n, 1 << 20) : 0;
    if (silentFor > static_cast<int> (mask) + kMaxSegment)  // nothing in the delay line either
    {
        gain.now = target;
        delayNow = delayNext = delay;
        fadeLeft = 0;
        idle.store (target == 0.0f, std::memory_order_relaxed);
        return;
    }

    // A new connection that waits has only silence to give at first. Fading that in would end in a click.
    filled = std::min (filled + n, longestDelay + kMaxSegment);
    if (fadeIn && filled - n < delayNow) target = 0;
    const float start = gain.now, step = (gain.advance (target, glide (automated ? kAutomationGlide : kFadeSeconds, rate, n)) - start) / static_cast<float> (n);
    if (fadeLeft == 0 && delay != delayNow) { delayNext = delay; fadeLeft = fadeLength; }
    for (int i = 0; i < n; ++i)
    {
        ringLeft[write & mask] = left[i];
        ringRight[write & mask] = right[i];
        auto at = (write - static_cast<std::uint32_t> (delayNow)) & mask;
        float l = ringLeft[at], r = ringRight[at];
        if (fadeLeft > 0)                                   // slide from one delay to the other without a jump
        {
            at = (write - static_cast<std::uint32_t> (delayNext)) & mask;
            const float f = 1.0f - static_cast<float> (--fadeLeft) / static_cast<float> (fadeLength);
            l += (ringLeft[at] - l) * f;
            r += (ringRight[at] - r) * f;
            if (fadeLeft == 0) delayNow = delayNext;
        }
        ++write;
        const float g = start + step * static_cast<float> (i + 1);
        toLeft[i] += lastLeft = l * g;
        toRight[i] += lastRight = r * g;
    }
    idle.store (target == 0.0f && gain.now == 0.0f && filled > delayNow, std::memory_order_relaxed);
}

void EdgeRuntime::settle (double rate, float* toLeft, float* toRight, int n) noexcept
{
    gain.now = 0;
    const float keep = std::exp (-1.0f / static_cast<float> (0.004 * rate));
    for (int i = 0; i < n; ++i) { toLeft[i] += lastLeft *= keep; toRight[i] += lastRight *= keep; }
    if (std::abs (lastLeft) + std::abs (lastRight) < 1.0e-6f) { lastLeft = lastRight = 0; idle.store (true, std::memory_order_relaxed); }
}

EffectRuntime::EffectRuntime (EffectType type, double r, bool fade, std::shared_ptr<PluginInstance> plugin)
    : info (effectInfo (type)), rate (r), fadeIn (fade), hosted (std::move (plugin)), processor (hosted != nullptr ? std::make_unique<PluginEffect> (hosted) : makeEffect (type, r)),
      mask (hosted != nullptr ? 32767u : 255u), ringLeft (mask + 1), ringRight (mask + 1) {}

void EffectRuntime::process (const EffectSlot& s, bool leaving, bool keyed, const PlayInfo& play, float* left, float* right, int n, bool automated) noexcept
{
    const bool on = ! s.bypass && ! leaving;
    // A new effect that looks ahead takes over once its first sound has come through.
    const bool waits = fadeIn && ! leaving && filled < latency();
    if (waits) filled += n;
    const float wantWet = on && ! waits ? s.mix : 0.0f, wantDelayed = leaving || waits ? 0.0f : 1.0f - wantWet, wantDirect = leaving || waits ? 1.0f : 0.0f;
    if (! primed)
    {
        values = s.values;
        wet.now = fadeIn ? 0.0f : wantWet;
        delayed.now = fadeIn ? 0.0f : wantDelayed;
        direct.now = fadeIn ? 1.0f : wantDirect;
        primed = true;
    }
    if (leaving && direct.now == 1.0f && wet.now == 0.0f && delayed.now == 0.0f) { idle.store (true, std::memory_order_relaxed); clearKey(); return; }
    idle.store (false, std::memory_order_relaxed);

    GlidingValues v;
    v.from = values;
    const float amount = glide (automated ? kAutomationGlide : 0.02, rate, n);
    for (std::size_t i = 0; i < info.params.size(); ++i)
    {
        const float target = s.values[i], range = info.params[i].high - info.params[i].low;
        values[i] = info.params[i].unit == Unit::choice || std::abs (target - values[i]) < range * 1.0e-6f ? target : values[i] + (target - values[i]) * amount;
        if (info.params[i].unit == Unit::choice) v.from[i] = target;
    }
    v.to = values;

    std::array<float, kMaxSegment> wetLeft, wetRight;
    std::copy (left, left + n, wetLeft.begin());
    std::copy (right, right + n, wetRight.begin());
    if (! keyed && hosted == nullptr) { std::copy (left, left + n, keyLeft.begin()); std::copy (right, right + n, keyRight.begin()); }
    processor->process (v, play, keyLeft.data(), keyRight.data(), wetLeft.data(), wetRight.data(), n);
    clearKey();

    const float fade = glide (automated ? kAutomationGlide : kFadeSeconds, rate, n), each = 1.0f / static_cast<float> (n);
    const float w0 = wet.now, d0 = delayed.now, x0 = direct.now;
    const float w1 = (wet.advance (wantWet, fade) - w0) * each, d1 = (delayed.advance (wantDelayed, fade) - d0) * each, x1 = (direct.advance (wantDirect, fade) - x0) * each;
    const auto lag = static_cast<std::uint32_t> (latency());
    for (int i = 0; i < n; ++i)
    {
        const auto k = static_cast<std::size_t> (i);
        ringLeft[write & mask] = left[i];
        ringRight[write & mask] = right[i];
        const auto old = (write++ - lag) & mask;
        const auto t = static_cast<float> (i + 1);
        const float w = w0 + w1 * t, d = d0 + d1 * t, x = x0 + x1 * t;
        left[i] = wetLeft[k] * w + ringLeft[old] * d + left[i] * x;
        right[i] = wetRight[k] * w + ringRight[old] * d + right[i] * x;
    }
}

void processTrack (const PlanTrack& track, const PlayInfo& play, double rate, int n) noexcept
{
    auto& t = *track.runtime;
    const auto count = static_cast<std::size_t> (n);
    // Balance: the centre is unchanged and turning to one side only lowers the other.
    const float wantLeft = track.volume * std::min (1.0f, 1.0f - track.pan) * (track.invertLeft ? -1.0f : 1.0f);
    const float wantRight = track.volume * std::min (1.0f, 1.0f + track.pan) * (track.invertRight ? -1.0f : 1.0f);
    float loudest = 0;
    for (std::size_t i = 0; i < count; ++i) loudest = std::max ({ loudest, std::abs (t.inLeft[i]), std::abs (t.inRight[i]) });

    // With no input and every tail finished there is nothing to work out. The wait is longer than the longest delay.
    if (loudest > 1.0e-7f) t.quietSamples = 0;
    t.silent = ! t.primed || t.quietSamples > static_cast<std::int64_t> ((kMaxDelaySeconds + 1.0) * rate);
    if (! t.primed)
    {
        t.gainLeft.now = wantLeft; t.gainRight.now = wantRight; t.gate.now = track.gate; t.width.now = track.width;
        t.primed = true;
        t.silent = false;
    }
    if (t.silent)
    {
        for (auto& s : track.slots) { s.runtime->clearKey(); if (s.leaving) s.runtime->idle.store (true, std::memory_order_relaxed); }
        t.gainLeft.now = wantLeft; t.gainRight.now = wantRight; t.gate.now = track.gate; t.width.now = track.width;
        t.preLeft.fill (0); t.preRight.fill (0); t.postLeft.fill (0); t.postRight.fill (0);
    }
    else
    {
        t.preLeft = t.inLeft;
        t.preRight = t.inRight;
        for (auto& s : track.slots) s.runtime->process (s.settings, s.leaving, s.keyed, play, t.preLeft.data(), t.preRight.data(), n, s.automated);

        const float fade = glide (track.automated ? kAutomationGlide : kFadeSeconds, rate, n), each = 1.0f / static_cast<float> (n);
        const float l0 = t.gainLeft.now, r0 = t.gainRight.now, g0 = t.gate.now, w0 = t.width.now;
        const float l1 = (t.gainLeft.advance (wantLeft, fade) - l0) * each, r1 = (t.gainRight.advance (wantRight, fade) - r0) * each;
        const float g1 = (t.gate.advance (track.gate, fade) - g0) * each, w1 = (t.width.advance (track.width, fade) - w0) * each;
        float peakLeft = 0, peakRight = 0, heard = 0;
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto k = static_cast<float> (i + 1);
            heard = std::max ({ heard, std::abs (t.preLeft[i]), std::abs (t.preRight[i]) });
            const float gate = g0 + g1 * k, mid = 0.5f * (t.preLeft[i] + t.preRight[i]) * gate, side = 0.5f * (t.preLeft[i] - t.preRight[i]) * gate * (w0 + w1 * k);
            t.preLeft[i] = mid + side;
            t.preRight[i] = mid - side;
            t.postLeft[i] = t.preLeft[i] * (l0 + l1 * k);
            t.postRight[i] = t.preRight[i] * (r0 + r1 * k);
            peakLeft = std::max (peakLeft, std::abs (t.postLeft[i]));
            peakRight = std::max (peakRight, std::abs (t.postRight[i]));
        }
        if (loudest <= 1.0e-7f) t.quietSamples = heard < 1.0e-6f ? t.quietSamples + n : 0;
        if (peakLeft > t.meter.left.load (std::memory_order_relaxed)) t.meter.left.store (peakLeft, std::memory_order_relaxed);
        if (peakRight > t.meter.right.load (std::memory_order_relaxed)) t.meter.right.store (peakRight, std::memory_order_relaxed);
    }
    if (t.scope.watched.load (std::memory_order_relaxed))
    {
        auto index = t.scope.index.load (std::memory_order_relaxed);
        for (std::size_t i = 0; i < count; ++i) t.scope.samples[index++ % TrackScope::size].store (0.5f * (t.preLeft[i] + t.preRight[i]), std::memory_order_relaxed);
        t.scope.index.store (index, std::memory_order_release);
    }
    t.inLeft.fill (0);
    t.inRight.fill (0);
    for (auto& e : track.edges)
        e.runtime->add (e.preFader ? t.preLeft.data() : t.postLeft.data(), e.preFader ? t.preRight.data() : t.postRight.data(), t.silent, e.gain, e.delay, rate, e.toLeft, e.toRight, n, e.automated);
}

// ---- Message thread -----------------------------------------------------------

void MixerBuilder::updateChain (TrackMemory& t, bool fade)
{
    const auto old = std::move (t.chain);
    t.chain.clear();
    for (auto& s : t.model.slots)
    {
        if (s.type == EffectType::none) continue;
        const auto plugin = s.type == EffectType::plugin && plugins ? plugins (s.id) : nullptr;
        if (s.type == EffectType::plugin && plugin == nullptr) continue;       // missing: the signal passes unchanged
        const auto it = std::find_if (old.begin(), old.end(), [&] (auto& m) { return m.settings.id == s.id && m.settings.type == s.type && m.runtime->plugin() == plugin.get(); });
        t.chain.push_back ({ s, it != old.end() ? it->runtime : std::make_shared<EffectRuntime> (s.type, rate, fade, plugin) });
    }
    // Removed effects keep their place while they fade.
    std::size_t place = 0;
    for (auto& m : old)
    {
        const auto here = std::find_if (t.chain.begin(), t.chain.end(), [&] (auto& c) { return c.runtime == m.runtime; });
        if (here != t.chain.end()) { place = static_cast<std::size_t> (here - t.chain.begin()) + 1; continue; }
        if ((m.leaving && m.runtime->idle) || m.age >= kMaxAge) continue;
        auto ghost = m;
        ghost.leaving = true;
        ++ghost.age;
        t.chain.insert (t.chain.begin() + static_cast<std::ptrdiff_t> (place++), std::move (ghost));
    }
}

MixerPlan MixerBuilder::build (const Project& project, double sampleRate)
{
    if (sampleRate != rate) { tracks.clear(); edges.clear(); rate = sampleRate; }
    const bool fade = ! tracks.empty();                      // the first plan starts at full strength
    const auto heard = audibility (project);

    // Tracks. Removed ones stay until their outputs have faded.
    for (auto& [id, t] : tracks) t.leaving = project.findMixerTrack (id) == nullptr;
    std::erase_if (tracks, [&] (auto& entry)
    {
        return entry.second.leaving && std::none_of (edges.begin(), edges.end(), [&] (auto& e)
        {
            return std::get<0> (e.first) != Kind::channel && std::get<1> (e.first) == entry.first && ! e.second.runtime->idle && e.second.age < kMaxAge;
        });
    });
    for (auto& m : project.mixer)
    {
        auto& t = tracks[m->id];
        if (t.runtime == nullptr) t.runtime = std::make_shared<TrackRuntime>();
        t.model = *m;
        updateChain (t, fade);
    }

    // Every connection the project asks for, with its gain.
    std::map<Key, float> wanted;
    for (auto& c : project.channels) wanted[{ Kind::channel, c->id, c->mixerTrack }] = 1.0f;
    std::set<Id> withAudio = monitored;
    for (auto& c : *project.clips) if (c.isAudio()) withAudio.insert (c.track);
    for (auto& t : project.tracks) if (withAudio.contains (t.id)) wanted[{ Kind::channel, t.id, t.mixerTrack }] = 1.0f;
    for (auto& s : project.sounds)
        if (s.routed && std::any_of (project.clips->begin(), project.clips->end(), [&] (auto& c) { return c.audio.source == s.source; })) wanted[{ Kind::channel, s.id, s.mixerTrack }] = 1.0f;
    for (auto& t : project.mixer)
    {
        if (t->id != kMasterId)
        {
            wanted[{ Kind::output, t->id, t->output }] = 1.0f;
            for (auto& s : t->sends) wanted[{ s.preFader ? Kind::preSend : Kind::send, t->id, s.target }] = s.level;
        }
        for (auto& s : t->slots) if (s.type != EffectType::none && s.sidechain != 0) wanted[{ Kind::sidechain, s.sidechain, s.id }] = 1.0f;
    }

    // Where each one arrives.
    struct Arrival { Id track = 0; std::size_t slot = 0; bool found = false; };
    const auto arrival = [&] (const Key& key) -> Arrival
    {
        const auto [kind, from, to] = key;
        if (kind != Kind::sidechain) return { to, 0, tracks.contains (to) };
        for (auto& [id, t] : tracks)
            for (std::size_t i = 0; i < t.chain.size(); ++i) if (t.chain[i].settings.id == to && ! t.chain[i].leaving) return { id, i, true };
        return {};
    };
    std::map<Id, std::vector<Id>> next;
    const auto reaches = [&] (Id from, Id to)
    {
        std::vector<Id> pending { from }, seen;
        while (! pending.empty())
        {
            const auto id = pending.back();
            pending.pop_back();
            if (id == to) return true;
            if (std::find (seen.begin(), seen.end(), id) != seen.end()) continue;
            seen.push_back (id);
            for (auto n : next[id]) pending.push_back (n);
        }
        return false;
    };
    struct Live { Key key; Arrival to; float gain; };
    std::vector<Live> live, cuts;
    std::map<Key, EdgeMemory> kept;
    const auto connect = [&] (const Key& key, float gain, EdgeMemory memory)
    {
        const auto to = arrival (key);
        const auto [kind, from, target] = key;
        if (! to.found) return false;
        if (kind != Kind::channel)
        {
            if (! tracks.contains (from) || reaches (to.track, from)) return false;
            next[from].push_back (to.track);
        }
        live.push_back ({ key, to, gain });
        kept[key] = std::move (memory);
        return true;
    };
    for (auto& [key, gain] : wanted)
    {
        const auto it = edges.find (key);
        connect (key, gain, { it != edges.end() ? it->second.runtime : std::make_shared<EdgeRuntime> (fade), 0 });
    }
    for (auto& [key, memory] : edges)                        // connections on their way out
        if (! wanted.contains (key) && ! memory.runtime->idle && memory.age < kMaxAge)
            if (std::get<0> (key) != Kind::channel || project.findChannel (std::get<1> (key)) != nullptr || project.findTrack (std::get<1> (key)) != nullptr || project.findSound (std::get<1> (key)) != nullptr)
                if (! connect (key, 0.0f, { memory.runtime, memory.age + 1 }))
                    if (const auto to = arrival (key); to.found && std::get<0> (key) != Kind::sidechain) { cuts.push_back ({ key, to, 0.0f }); kept[key] = { memory.runtime, memory.age + 1 }; }
    edges = std::move (kept);

    // Sources before targets.
    std::vector<Id> order, seen;
    const auto visit = [&] (auto& self, Id id) -> void
    {
        if (std::find (seen.begin(), seen.end(), id) != seen.end()) return;
        seen.push_back (id);
        for (auto n : next[id]) self (self, n);
        order.push_back (id);
    };
    for (auto& [id, t] : tracks) visit (visit, id);
    std::reverse (order.begin(), order.end());

    // Delay compensation: every signal waits for the slowest one that arrives with it.
    std::map<Id, int> arrives, leaves, channelLatency;
    for (auto& c : project.channels)
        if (const auto plugin = c->type == ChannelType::plugin && plugins ? plugins (c->id) : nullptr; plugin != nullptr) channelLatency[c->id] = plugin->latency();
    const auto before = [&] (const Arrival& to)              // latency between a track's input and one of its slots
    {
        int sum = 0;
        const auto& chain = tracks[to.track].chain;
        for (std::size_t i = 0; i < to.slot; ++i) if (! chain[i].leaving) sum += chain[i].runtime->latency();
        return sum;
    };
    for (auto id : order)
    {
        int in = 0;
        for (auto& e : live)
            if (e.to.track == id) in = std::max (in, (std::get<0> (e.key) == Kind::channel ? channelLatency : leaves)[std::get<1> (e.key)] - before (e.to));
        arrives[id] = in;
        for (auto& s : tracks[id].chain) if (! s.leaving) in += s.runtime->latency();
        leaves[id] = in;
    }

    MixerPlan plan;
    plan.latency = leaves[kMasterId];
    plan.master = tracks[kMasterId].runtime;
    for (auto& c : cuts) { const auto& t = tracks[c.to.track].runtime; plan.cuts.push_back ({ .runtime = edges[c.key].runtime, .target = t, .toLeft = t->inLeft.data(), .toRight = t->inRight.data() }); }
    const auto edgeFor = [&] (const Live& e, int sourceLatency)
    {
        PlanEdge p;
        auto& t = tracks[e.to.track];
        p.runtime = edges[e.key].runtime;
        p.target = t.runtime;
        const auto kind = std::get<0> (e.key);
        if (kind == Kind::sidechain)
        {
            p.targetEffect = t.chain[e.to.slot].runtime;
            p.toLeft = p.targetEffect->keyLeft.data();
            p.toRight = p.targetEffect->keyRight.data();
        }
        else { p.toLeft = t.runtime->inLeft.data(); p.toRight = t.runtime->inRight.data(); }
        p.gain = e.gain;
        p.delay = arrives[e.to.track] + before (e.to) - sourceLatency;
        p.preFader = kind == Kind::preSend || kind == Kind::sidechain;
        p.isSend = (kind == Kind::send || kind == Kind::preSend) && wanted.contains (e.key);
        p.sendTo = p.isSend ? std::get<2> (e.key) : 0;
        return p;
    };
    for (auto& c : project.channels)
    {
        auto& list = plan.channelEdges.emplace_back();
        for (auto& e : live) if (std::get<0> (e.key) == Kind::channel && std::get<1> (e.key) == c->id) list.push_back (edgeFor (e, channelLatency[c->id]));
    }
    const auto clipEdges = [&] (Id id)
    {
        auto& list = plan.clipEdges.emplace_back();
        for (auto& e : live) if (std::get<0> (e.key) == Kind::channel && std::get<1> (e.key) == id) list.push_back (edgeFor (e, 0));
    };
    for (auto& t : project.tracks) clipEdges (t.id);
    for (auto& s : project.sounds) clipEdges (s.id);
    for (auto id : order)
    {
        const auto& t = tracks[id];
        PlanTrack p;
        p.id = id;
        p.runtime = t.runtime;
        bool open = false;
        for (std::size_t i = 0; i < project.mixer.size(); ++i) if (project.mixer[i]->id == id) open = heard.open[i];
        p.gate = open || (t.leaving && ! t.model.mute) ? 1.0f : 0.0f;
        p.width = t.model.width;
        p.volume = t.model.volume;
        p.pan = t.model.pan;
        p.invertLeft = t.model.invertLeft;
        p.invertRight = t.model.invertRight;
        p.arrives = arrives[id];
        p.leaves = leaves[id];
        int late = p.arrives;
        for (auto& s : t.chain)
        {
            p.slots.push_back ({ s.settings, s.runtime, s.leaving, s.settings.sidechain != 0 && ! s.leaving, late });
            if (! s.leaving) late += s.runtime->latency();
        }
        for (auto& e : live) if (std::get<0> (e.key) != Kind::channel && std::get<1> (e.key) == id) p.edges.push_back (edgeFor (e, leaves[id]));
        plan.tracks.push_back (std::move (p));
    }
    return plan;
}

std::pair<float, float> MixerBuilder::takePeaks (Id id)
{
    const auto it = tracks.find (id);
    if (it == tracks.end()) return {};
    auto& m = it->second.runtime->meter;
    return { m.left.exchange (0.0f, std::memory_order_relaxed), m.right.exchange (0.0f, std::memory_order_relaxed) };
}

void MixerBuilder::watchScope (Id id, bool on)
{
    if (const auto it = tracks.find (id); it != tracks.end()) it->second.runtime->scope.watched.store (on, std::memory_order_relaxed);
}

bool MixerBuilder::readScope (Id id, std::array<float, TrackScope::size>& to) const
{
    const auto it = tracks.find (id);
    if (it == tracks.end()) return false;
    const auto& scope = it->second.runtime->scope;
    const auto end = scope.index.load (std::memory_order_acquire);
    for (std::uint32_t i = 0; i < TrackScope::size; ++i) to[i] = scope.samples[(end + i) % TrackScope::size].load (std::memory_order_relaxed);
    return true;
}

float MixerBuilder::reduction (Id slot) const
{
    for (auto& [id, t] : tracks)
        for (auto& s : t.chain) if (s.settings.id == slot && ! s.leaving) return s.runtime->takeReduction();
    return 0;
}
} // namespace son
