#include "Automation.h"
#include <set>

namespace son
{
// ---- Curves ---------------------------------------------------------------

double bentLine (double t, float bend) noexcept
{
    const double k = bend * kBendRange;
    return std::abs (k) < 1.0e-3 ? t : std::expm1 (k * t) / std::expm1 (k);
}

float curveValue (const AutomationCurve& c, double at) noexcept
{
    const auto& p = c.points;
    if (p.empty()) return 0;
    if (c.loop > 0) { at = std::fmod (at, static_cast<double> (c.loop)); if (at < 0) at += static_cast<double> (c.loop); }
    const auto next = std::upper_bound (p.begin(), p.end(), at, [] (double t, const AutomationPoint& x) { return t < static_cast<double> (x.at); });
    if (next == p.begin()) return p.front().value;
    const auto& a = *std::prev (next);
    if (next == p.end() || a.hold) return a.value;
    const double t = (at - static_cast<double> (a.at)) / static_cast<double> (next->at - a.at);
    return a.value + (next->value - a.value) * static_cast<float> (bentLine (t, a.bend));
}

std::vector<Tick> curveJumps (const AutomationCurve& c)
{
    std::vector<Tick> jumps;
    if (c.loop > 0) jumps.push_back (0);
    for (std::size_t i = 1; i < c.points.size(); ++i)
        if (const auto &a = c.points[i - 1], &b = c.points[i]; a.value != b.value && (a.hold || a.at == b.at)) jumps.push_back (b.at);
    return jumps;
}

std::size_t addPoint (AutomationPoints& points, Tick at, float value)
{
    const auto it = std::upper_bound (points.begin(), points.end(), at, [] (Tick t, const AutomationPoint& x) { return t < x.at; });
    const bool hold = it != points.begin() && std::prev (it)->hold;
    return static_cast<std::size_t> (points.insert (it, { std::max<Tick> (0, at), std::clamp (value, 0.0f, 1.0f), 0.0f, hold }) - points.begin());
}

void movePoint (AutomationPoints& points, std::size_t i, Tick at, float value)
{
    if (i >= points.size()) return;
    const Tick low = i > 0 ? points[i - 1].at : 0, high = i + 1 < points.size() ? points[i + 1].at : std::max (low, at);
    points[i].at = std::clamp (at, low, std::max (low, high));
    points[i].value = std::clamp (value, 0.0f, 1.0f);
}

void removePoint (AutomationPoints& points, std::size_t i)
{
    if (points.size() > 1 && i < points.size()) points.erase (points.begin() + static_cast<std::ptrdiff_t> (i));
}

void bendThrough (AutomationPoints& points, std::size_t i, float value)
{
    if (i + 1 >= points.size() || points[i].value == points[i + 1].value) return;
    const double part = std::clamp (static_cast<double> ((value - points[i].value) / (points[i + 1].value - points[i].value)), 0.001, 0.999);
    points[i].bend = static_cast<float> (std::clamp (2.0 * std::log (1.0 / part - 1.0) / kBendRange, -1.0, 1.0));
    points[i].hold = false;
}

void drawLine (AutomationPoints& points, Tick from, float fromValue, Tick to, float toValue)
{
    if (from > to) { std::swap (from, to); std::swap (fromValue, toValue); }
    std::erase_if (points, [=] (auto& p) { return p.at >= from && p.at <= to; });
    auto it = std::lower_bound (points.begin(), points.end(), from, [] (const AutomationPoint& x, Tick t) { return x.at < t; });
    if (it != points.begin()) { auto& before = *std::prev (it); before.bend = 0; before.hold = false; }
    it = points.insert (it, { from, std::clamp (fromValue, 0.0f, 1.0f) });
    if (to > from) points.insert (std::next (it), { to, std::clamp (toValue, 0.0f, 1.0f) });
}

void simplify (AutomationPoints& points, Tick from, Tick to, float tolerance)
{
    const auto inside = [=] (const AutomationPoint& p) { return p.at >= from && p.at <= to; };
    const auto first = static_cast<std::size_t> (std::find_if (points.begin(), points.end(), inside) - points.begin());
    const auto count = static_cast<std::size_t> (std::count_if (points.begin(), points.end(), inside));
    if (count < 3) return;
    std::vector<bool> keep (points.size(), true);
    std::vector<std::pair<std::size_t, std::size_t>> pending { { first, first + count - 1 } };
    while (! pending.empty())
    {
        const auto [a, b] = pending.back();
        pending.pop_back();
        float worst = 0;
        std::size_t at = a;
        for (auto i = a + 1; i < b; ++i)
        {
            const float t = static_cast<float> (points[i].at - points[a].at) / static_cast<float> (std::max<Tick> (1, points[b].at - points[a].at));
            const float off = std::abs (points[i].value - (points[a].value + (points[b].value - points[a].value) * t));
            if (off > worst) { worst = off; at = i; }
        }
        if (worst > tolerance) { pending.push_back ({ a, at }); pending.push_back ({ at, b }); }
        else for (auto i = a + 1; i < b; ++i) keep[i] = false;
    }
    AutomationPoints kept;
    for (std::size_t i = 0; i < points.size(); ++i) if (keep[i]) kept.push_back (points[i]);
    points = std::move (kept);
}

// ---- Targets --------------------------------------------------------------

ParamScale::ParamScale (const ParamInfo& p) noexcept
    : low (p.low), high (p.high), exponent (p.isLinear() ? 1.0f : std::log ((p.middle - p.low) / (p.high - p.low)) / std::log (0.5f)), steps (p.unit == Unit::choice) {}
float ParamScale::value (float p) const noexcept
{
    p = std::clamp (p, 0.0f, 1.0f);
    const float v = low + (high - low) * (exponent == 1.0f ? p : std::pow (p, exponent));
    return steps ? std::round (v) : v;
}
float ParamScale::position (float v) const noexcept
{
    const float p = std::clamp ((v - low) / (high - low), 0.0f, 1.0f);
    return exponent == 1.0f ? p : std::pow (p, 1.0f / exponent);
}

namespace
{
const std::string kSend = "send:", kPlugin = "plugin:";
// The ranges are those of the sliders, so a point halfway up means a slider in the middle.
const ParamInfo kChannelVolume { "volume", "Volume", Unit::gain, 0, 1.25f, 0.75f, 0.3125f }, kFader { "volume", "Volume", Unit::gain, 0, kMaxFader, 1, kMaxFader / 4 },
                kPan { "pan", "Pan", Unit::pan, -1, 1, 0 }, kWidth { "width", "Width", Unit::percent, 0, 2, 1 }, kSendLevel { "send", "Send", Unit::gain, 0, kMaxFader, 0.5f, kMaxFader / 4 },
                kMix { "mix", "Mix", Unit::percent, 0, 1, 1 }, kPluginValue { "plugin", "Plugin", Unit::percent, 0, 1, 0 };

struct SamplerParam { ParamInfo info; float& (*field) (SamplerParams&); };
const std::vector<SamplerParam>& samplerParams()
{
    static const std::vector<SamplerParam> list {
        { { "pitch", "Pitch", Unit::semitones, -kPitchSpan, kPitchSpan, 0 }, [] (SamplerParams& s) -> float& { return s.pitch; } },
        { { "cutoffHz", "Cutoff", Unit::hertz, 20, 20000, 4000, 900 }, [] (SamplerParams& s) -> float& { return s.cutoffHz; } },
        { { "resonance", "Resonance", Unit::percent, 0, 1, 0.2f }, [] (SamplerParams& s) -> float& { return s.resonance; } } };
    return list;
}

std::optional<TargetInfo> pluginTarget (const std::string& owner, Id id, const std::string& param, const PluginLookup& plugins)
{
    const auto plugin = plugins ? plugins (id) : nullptr;
    const int index = plugin != nullptr && param.starts_with (kPlugin) ? plugin->parameterIndex (param.substr (kPlugin.size())) : -1;
    if (index < 0) return {};
    return TargetInfo { owner, plugin->parameterName (index), kPluginValue, plugin->parameter (index), plugin, index };
}
}

float* synthField (SynthParams& s, const std::string& key)
{
    const int i = synthIndex (key);
    return i < 0 ? nullptr : &s[i];
}

float* samplerField (SamplerParams& s, const std::string& key)
{
    for (auto& p : samplerParams()) if (key == p.info.key) return &p.field (s);
    return nullptr;
}

std::optional<TargetInfo> findTarget (const Project& p, const AutomationTarget& target, const PluginLookup& plugins)
{
    const auto& key = target.param;
    if (key.empty()) return {};
    if (const auto* c = target.owner != kMasterId ? p.findChannel (target.owner) : nullptr)
    {
        if (key == "volume") return TargetInfo { c->name, "volume", kChannelVolume, c->volume, {} };
        if (key == "pan") return TargetInfo { c->name, "pan", kPan, c->pan, {} };
        if (c->type == ChannelType::plugin) return pluginTarget (c->name, c->id, key, plugins);
        if (c->type == ChannelType::sampler)
        {
            auto sampler = c->sampler;
            for (auto& s : samplerParams()) if (key == s.info.key) return TargetInfo { c->name, s.info.label, s.info, s.field (sampler), {} };
            return {};
        }
        const int i = synthIndex (key);
        if (i < 0) return {};
        const auto& s = synthTable()[static_cast<std::size_t> (i)];
        return TargetInfo { c->name, s.group + ' ' + s.info.label, s.info, c->synth[i], {} };
    }
    for (auto& t : p.mixer)
    {
        if (t->id == target.owner)
        {
            const auto name = t->id == kMasterId ? t->name : "Mixer " + t->name;
            if (key == "volume") return TargetInfo { name, "volume", kFader, t->volume, {} };
            if (key == "pan") return TargetInfo { name, "pan", kPan, t->pan, {} };
            if (key == "width") return TargetInfo { name, "width", kWidth, t->width, {} };
            for (auto& s : t->sends)
                if (const auto* to = p.findMixerTrack (s.target); to != nullptr && key == kSend + std::to_string (s.target)) return TargetInfo { name, "send to " + to->name, kSendLevel, s.level, {} };
            return {};
        }
        for (auto& s : t->slots)
        {
            if (s.type == EffectType::none || s.id != target.owner) continue;
            const auto& info = effectInfo (s.type);
            const auto name = t->name + ": " + (s.type == EffectType::plugin ? s.plugin.name : std::string (info.name));
            if (key == "mix") return TargetInfo { name, "mix", kMix, s.mix, {} };
            if (s.type == EffectType::plugin) return pluginTarget (name, s.id, key, plugins);
            for (std::size_t i = 0; i < info.params.size(); ++i) if (key == info.params[i].key) return TargetInfo { name, info.params[i].label, info.params[i], s.values[i], {} };
            return {};
        }
    }
    return {};
}

std::vector<AutomationTarget> targetsOf (const Project& p, Id owner, const PluginLookup& plugins)
{
    std::vector<AutomationTarget> list;
    const auto add = [&] (const std::string& key) { list.push_back ({ owner, key }); };
    const auto addPlugin = [&] { if (const auto plugin = plugins ? plugins (owner) : nullptr) for (auto& id : plugin->automatable()) add (kPlugin + id); };
    if (const auto* c = owner != kMasterId ? p.findChannel (owner) : nullptr)
    {
        add ("volume"); add ("pan");
        if (c->type == ChannelType::synth) for (auto& s : synthTable()) add (s.info.key);
        if (c->type == ChannelType::sampler) for (auto& s : samplerParams()) add (s.info.key);
        if (c->type == ChannelType::plugin) addPlugin();
        return list;
    }
    for (auto& t : p.mixer)
    {
        if (t->id == owner)
        {
            add ("volume"); add ("pan"); add ("width");
            for (auto& s : t->sends) add (kSend + std::to_string (s.target));
            return list;
        }
        for (auto& s : t->slots)
        {
            if (s.type == EffectType::none || s.id != owner) continue;
            add ("mix");
            for (auto& info : effectInfo (s.type).params) add (info.key);
            if (s.type == EffectType::plugin) addPlugin();
            return list;
        }
    }
    return list;
}

// ---- Clips ----------------------------------------------------------------

std::map<AutomationTarget, AutomationLane> automationLanes (const Project& p)
{
    std::map<AutomationTarget, std::vector<const Clip*>> clips;
    for (auto& c : *p.clips)
        if (c.isAutomation() && ! c.muted)
            if (const auto* t = p.findTrack (c.track); t != nullptr && ! t->mute) clips[c.automation->target].push_back (&c);

    std::map<AutomationTarget, AutomationLane> lanes;
    for (auto& [target, list] : clips)
    {
        std::stable_sort (list.begin(), list.end(), [] (auto* a, auto* b) { return a->start < b->start; });
        struct Edge { Tick at; bool begins; std::size_t clip; };
        std::vector<Edge> edges;
        for (std::size_t i = 0; i < list.size(); ++i) { edges.push_back ({ list[i]->start, true, i }); edges.push_back ({ list[i]->end(), false, i }); }
        std::sort (edges.begin(), edges.end(), [] (auto& a, auto& b) { return a.at < b.at; });
        auto& lane = lanes[target];
        std::set<std::size_t> open;                          // the last one started last
        const Clip* current = nullptr;
        for (std::size_t i = 0; i < edges.size();)
        {
            const Tick at = edges[i].at;
            for (; i < edges.size() && edges[i].at == at; ++i) { if (edges[i].begins) open.insert (edges[i].clip); else open.erase (edges[i].clip); }
            const auto* chosen = open.empty() ? nullptr : list[*open.rbegin()];
            if (current != nullptr) lane.back().to = at;
            if (chosen != nullptr && chosen != current) lane.push_back ({ at, at, chosen->start - chosen->offset, chosen->automation });
            current = chosen;
        }
    }
    return lanes;
}

std::optional<float> laneValue (const AutomationLane& lane, double tick) noexcept
{
    const auto next = std::upper_bound (lane.begin(), lane.end(), tick, [] (double t, const AutomationSpan& s) { return t < static_cast<double> (s.from); });
    if (next == lane.begin()) return {};
    const auto& s = *std::prev (next);
    return curveValue (*s.curve, std::min (tick, static_cast<double> (s.to) - 0.001) - static_cast<double> (s.origin));
}

Id addAutomationClip (Project& p, const AutomationTarget& target, const std::string& name, float position)
{
    const Tick start = p.hasLoop() ? p.loopStart : 0, end = p.hasLoop() ? p.loopEnd : p.clips->empty() ? p.timeSignature.barTicks() * 4 : songLength (p);
    struct Use { bool automation = false, other = false, free = true; };
    std::map<Id, Use> uses;
    for (auto& c : *p.clips)
    {
        auto& u = uses[c.track];
        (c.isAutomation() ? u.automation : u.other) = true;
        if (c.start < end && c.end() > start) u.free = false;
    }
    const auto find = [&] (auto&& suits) -> Id { for (auto& t : p.tracks) if (suits (uses[t.id])) return t.id; return 0; };
    Id track = find ([] (const Use& u) { return u.automation && ! u.other && u.free; });
    if (track == 0) track = find ([] (const Use& u) { return ! u.automation && ! u.other; });
    if (track == 0) track = addTrack (p, "Automation");

    Clip c;
    c.id = p.nextId++;
    c.track = track;
    c.start = start;
    c.length = end - start;
    AutomationCurve curve;
    curve.target = target;
    curve.name = name;
    curve.points = { { 0, position }, { c.length, position } };
    c.automation = std::move (curve);
    p.clips.write().push_back (c);
    return c.id;
}
} // namespace son
