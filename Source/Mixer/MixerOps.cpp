#include "MixerOps.h"

namespace son
{
namespace
{
int indexOf (const Project& p, Id id)
{
    for (std::size_t i = 0; i < p.mixer.size(); ++i) if (p.mixer[i]->id == id) return static_cast<int> (i);
    return -1;
}
bool validSlot (int i) { return i >= 0 && i < kEffectSlots; }
}

Id addMixerTrack (Project& p, std::string name)
{
    MixerTrack t;
    t.id = p.nextId++;
    t.name = name.empty() ? "Insert " + std::to_string (p.mixer.size()) : std::move (name);
    t.colour = static_cast<int> (p.mixer.size()) % 6;
    t.volume = 1.0f;
    p.mixer.emplace_back (std::move (t));
    return p.mixer.back()->id;
}

Id cloneMixerTrack (Project& p, Id source)
{
    const int at = indexOf (p, source);
    if (at <= 0) return 0;
    auto copy = *p.mixer[static_cast<std::size_t> (at)];
    copy.id = p.nextId++;
    copy.name += " 2";
    for (auto& s : copy.slots) if (s.type != EffectType::none) s.id = p.nextId++;
    const auto id = copy.id;
    p.mixer.insert (p.mixer.begin() + at + 1, Cow<MixerTrack> (std::move (copy)));
    return id;
}

void removeMixerTrack (Project& p, Id id)
{
    const auto* gone = p.findMixerTrack (id);
    if (id == kMasterId || gone == nullptr) return;
    const auto heir = gone->output;
    std::erase_if (p.mixer, [=] (auto& t) { return t->id == id; });
    for (auto& c : p.channels) if (c->mixerTrack == id) c.write().mixerTrack = heir;
    for (auto& t : p.tracks) if (t.mixerTrack == id) t.mixerTrack = heir;
    for (auto& s : p.sounds) if (s.mixerTrack == id) s.mixerTrack = heir;
    for (auto& t : p.mixer)
    {
        const bool sends = std::any_of (t->sends.begin(), t->sends.end(), [=] (auto& s) { return s.target == id; });
        const bool keyed = std::any_of (t->slots.begin(), t->slots.end(), [=] (auto& s) { return s.sidechain == id; });
        if (t->output != id && ! sends && ! keyed) continue;
        auto& w = t.write();
        if (w.output == id) w.output = heir;
        std::erase_if (w.sends, [=] (auto& s) { return s.target == id; });
        for (auto& s : w.slots) if (s.sidechain == id) s.sidechain = 0;
    }
}

void moveMixerTrack (Project& p, Id id, int newIndex)
{
    const int at = indexOf (p, id);
    if (at <= 0) return;
    auto moved = p.mixer[static_cast<std::size_t> (at)];
    p.mixer.erase (p.mixer.begin() + at);
    p.mixer.insert (p.mixer.begin() + std::clamp (newIndex, 1, static_cast<int> (p.mixer.size())), std::move (moved));
}

bool feeds (const Project& p, Id from, Id to)
{
    std::vector<Id> pending { from }, seen;
    while (! pending.empty())
    {
        const auto id = pending.back();
        pending.pop_back();
        if (id == to) return true;
        if (std::find (seen.begin(), seen.end(), id) != seen.end()) continue;
        seen.push_back (id);
        if (id != kMasterId)
            if (const auto* t = p.findMixerTrack (id))
            {
                pending.push_back (t->output);
                for (auto& s : t->sends) pending.push_back (s.target);
            }
        for (auto& t : p.mixer)
            for (auto& s : t->slots) if (s.sidechain != 0 && s.sidechain == id) pending.push_back (t->id);
    }
    return false;
}

bool canRoute (const Project& p, Id from, Id to)
{
    return from != kMasterId && from != to && p.findMixerTrack (from) != nullptr && p.findMixerTrack (to) != nullptr && ! feeds (p, to, from);
}

bool setOutput (Project& p, Id track, Id target)
{
    if (! canRoute (p, track, target)) return false;
    auto* t = p.editMixerTrack (track);
    t->output = target;
    std::erase_if (t->sends, [=] (auto& s) { return s.target == target; });  // it now gets the whole signal
    return true;
}

bool addSend (Project& p, Id track, Id target, float level)
{
    if (! canRoute (p, track, target)) return false;
    auto* t = p.editMixerTrack (track);
    if (t->output == target || std::any_of (t->sends.begin(), t->sends.end(), [=] (auto& s) { return s.target == target; })) return false;
    t->sends.push_back ({ target, level, false });
    return true;
}

void removeSend (Project& p, Id track, Id target)
{
    if (auto* t = p.editMixerTrack (track)) std::erase_if (t->sends, [=] (auto& s) { return s.target == target; });
}

void setEffect (Project& p, Id track, int slot, EffectType type)
{
    auto* t = p.editMixerTrack (track);
    if (t == nullptr || ! validSlot (slot)) return;
    EffectSlot s;
    s.type = type;
    if (type != EffectType::none)
    {
        s.id = p.nextId++;
        s.mix = effectInfo (type).mix;
        s.values = defaultValues (type);
    }
    t->slots[static_cast<std::size_t> (slot)] = s;
}

void setPlugin (Project& p, Id track, int slot, PluginRef plugin)
{
    setEffect (p, track, slot, EffectType::plugin);
    if (auto* t = p.editMixerTrack (track); t != nullptr && validSlot (slot)) t->slots[static_cast<std::size_t> (slot)].plugin = std::move (plugin);
}

void moveEffect (Project& p, Id track, int from, int to)
{
    auto* t = p.editMixerTrack (track);
    if (t == nullptr || ! validSlot (from) || ! validSlot (to) || from == to) return;
    const auto begin = t->slots.begin();
    // A new instance, so the engine can fade between the two orders. Plugins are too slow to load for that, so they just move.
    if (const auto type = t->slots[static_cast<std::size_t> (from)].type; type != EffectType::none && type != EffectType::plugin)
        t->slots[static_cast<std::size_t> (from)].id = p.nextId++;
    if (from < to) std::rotate (begin + from, begin + from + 1, begin + to + 1);
    else           std::rotate (begin + to, begin + from, begin + from + 1);
}

void setRackModule (EffectSlot& s, int place, RackModule module)
{
    if (s.type != EffectType::rack || place < 0 || place >= kRackPlaces) return;
    const auto wanted = static_cast<float> (module);
    auto& here = s.values[static_cast<std::size_t> (rack::place1 + place)];
    if (module != RackModule::none)
        for (int i = 0; i < kRackPlaces; ++i)
            if (auto& there = s.values[static_cast<std::size_t> (rack::place1 + i)]; there == wanted) there = here;
    here = wanted;
}

void swapRackModules (EffectSlot& s, int from, int to)
{
    if (s.type != EffectType::rack || from < 0 || to < 0 || from >= kRackPlaces || to >= kRackPlaces) return;
    std::swap (s.values[static_cast<std::size_t> (rack::place1 + from)], s.values[static_cast<std::size_t> (rack::place1 + to)]);
}

bool setSidechain (Project& p, Id track, int slot, Id source)
{
    auto* t = p.editMixerTrack (track);
    if (t == nullptr || ! validSlot (slot)) return false;
    auto& s = t->slots[static_cast<std::size_t> (slot)];
    const auto before = s.sidechain;
    s.sidechain = 0;
    if (source == 0) return true;
    if ((s.type == EffectType::compressor || s.type == EffectType::plugin) && canRoute (p, source, track)) { s.sidechain = source; return true; }
    s.sidechain = before;
    return false;
}

void setChain (Project& p, Id track, std::array<EffectSlot, kEffectSlots> chain)
{
    auto* t = p.editMixerTrack (track);
    if (t == nullptr) return;
    for (auto& s : chain)
    {
        s.id = s.type == EffectType::none ? 0 : p.nextId++;
        s.sidechain = 0;
    }
    t->slots = std::move (chain);
}

void sanitiseRoutes (Project& p)
{
    // Take every route out, then put back the ones that are allowed.
    const auto wanted = p.mixer;
    for (auto& t : p.mixer)
    {
        auto& w = t.write();
        w.output = kMasterId;
        w.sends.clear();
        for (auto& s : w.slots) s.sidechain = 0;
    }
    for (auto& t : wanted) if (t->id != kMasterId) setOutput (p, t->id, t->output);
    for (auto& t : wanted)
    {
        for (auto& s : t->sends)
            if (addSend (p, t->id, s.target, s.level)) p.editMixerTrack (t->id)->sends.back().preFader = s.preFader;
        for (int i = 0; i < kEffectSlots; ++i)
            if (const auto key = t->slots[static_cast<std::size_t> (i)].sidechain; key != 0) setSidechain (p, t->id, i, key);
    }
    for (auto& c : p.channels) if (p.findMixerTrack (c->mixerTrack) == nullptr) c.write().mixerTrack = kMasterId;
    for (auto& t : p.tracks) if (p.findMixerTrack (t.mixerTrack) == nullptr) t.mixerTrack = kMasterId;
    for (auto& s : p.sounds) if (p.findMixerTrack (s.mixerTrack) == nullptr) s.mixerTrack = kMasterId;
}

Audibility audibility (const Project& p)
{
    const auto n = p.mixer.size();
    Audibility a { std::vector<bool> (n, true), std::vector<bool> (n, true) };
    if (std::any_of (p.mixer.begin(), p.mixer.end(), [] (auto& t) { return t->solo && t->id != kMasterId; }))
    {
        // A solo also opens whatever feeds the track, and the path from it to the master.
        std::vector<bool> above (n), below (n);
        for (std::size_t i = 0; i < n; ++i) above[i] = below[i] = p.mixer[i]->solo && p.mixer[i]->id != kMasterId;
        for (std::size_t pass = 0; pass < n; ++pass)
            for (std::size_t i = 0; i < n; ++i)
            {
                if (p.mixer[i]->id == kMasterId) continue;
                const auto link = [&] (Id target)
                {
                    const int k = indexOf (p, target);
                    if (k < 0) return;
                    const auto t = static_cast<std::size_t> (k);
                    if (above[t]) above[i] = true;
                    if (below[i]) below[t] = true;
                };
                link (p.mixer[i]->output);
                for (auto& s : p.mixer[i]->sends) link (s.target);
            }
        for (std::size_t i = 0; i < n; ++i) { a.open[i] = above[i] || below[i]; a.sources[i] = above[i]; }
    }
    for (std::size_t i = 0; i < n; ++i) if (p.mixer[i]->mute) a.open[i] = false;
    return a;
}
} // namespace son
