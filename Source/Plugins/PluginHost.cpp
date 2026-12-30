#include "PluginHost.h"

namespace son
{
namespace
{
constexpr double kSettleMs = 500;                    // quiet time before a change counts as finished
constexpr double kAfterLoadMs = 1500;                // plugins often report changes of their own just after loading or opening
double nowMs() { return juce::Time::getMillisecondCounterHiRes(); }
}

std::vector<std::pair<Id, const PluginRef*>> pluginsOf (const Project& p)
{
    std::vector<std::pair<Id, const PluginRef*>> result;
    for (auto& c : p.channels) if (c->type == ChannelType::plugin) result.emplace_back (c->id, &c->plugin);
    for (auto& t : p.mixer) for (auto& s : t->slots) if (s.type == EffectType::plugin) result.emplace_back (s.id, &s.plugin);
    return result;
}

PluginRef* pluginOf (Project& p, Id owner)
{
    for (auto& c : p.channels) if (c->id == owner && c->type == ChannelType::plugin) return &c.write().plugin;
    for (auto& t : p.mixer)
        for (std::size_t i = 0; i < t->slots.size(); ++i)
            if (t->slots[i].id == owner && t->slots[i].type == EffectType::plugin) return &t.write().slots[i].plugin;
    return nullptr;
}

Cow<std::string>* pluginState (Project& p, Id owner)
{
    auto* ref = pluginOf (p, owner);
    return ref != nullptr ? &ref->state : nullptr;
}

void PluginHost::apply (Entry& e)
{
    e.plugin->setState (*e.ref.state);
    e.actual = e.plugin->state();
    e.seenEdits = e.plugin->edits();
    e.changedAt = 0;
    e.appliedAt = nowMs();
}

void PluginHost::sync (const Project& project, double sampleRate)
{
    const auto wanted = pluginsOf (project);
    for (auto it = entries.begin(); it != entries.end();)
    {
        const auto match = std::find_if (wanted.begin(), wanted.end(), [&] (auto& w) { return w.first == it->first; });
        if (match != wanted.end() && match->second->uid == it->second.ref.uid) { ++it; continue; }
        if (onRemoved) onRemoved (it->first);
        it = entries.erase (it);
    }
    if (sampleRate != rate)
    {
        rate = sampleRate;
        for (auto& [id, e] : entries) if (e.plugin != nullptr) e.plugin->prepare (rate);
    }
    for (auto& [id, ref] : wanted)
    {
        const auto [it, isNew] = entries.try_emplace (id);
        auto& e = it->second;
        if (isNew)
        {
            e.ref = *ref;
            if (const auto description = catalog.find (*ref))
            {
                const PluginCatalog::LoadGuard guard (catalog, description->fileOrIdentifier);
                juce::String error;
                e.plugin = PluginInstance::create (*description, rate, false, error);
                if (e.plugin == nullptr) e.error = juce::String::fromUTF8 (ref->name.c_str()) + " did not load: " + error;
                else { apply (e); if (! ref->state->empty()) e.plugin->prepare (rate); e.latency = e.plugin->latency(); }
            }
            else e.error = catalog.problemWith (*ref);
        }
        else if (! (e.ref.state == ref->state))
        {
            e.ref.state = ref->state;
            if (e.plugin != nullptr) apply (e);
        }
        else e.ref.state = ref->state;                                   // share storage, so the next comparison is instant
    }
}

std::shared_ptr<PluginInstance> PluginHost::instance (Id owner) const
{
    const auto it = entries.find (owner);
    return it != entries.end() ? it->second.plugin : nullptr;
}

juce::String PluginHost::problem (Id owner) const
{
    const auto it = entries.find (owner);
    return it != entries.end() ? it->second.error : juce::String();
}

void PluginHost::windowOpened (Id owner)
{
    const auto it = entries.find (owner);
    if (it == entries.end() || it->second.plugin == nullptr) return;
    it->second.plugin->windowOpened = true;
    it->second.appliedAt = nowMs();
}

void PluginHost::beginProject()
{
    for (auto& [id, e] : entries)
        if (e.plugin != nullptr) { if (onRemoved) onRemoved (id); e.plugin->windowOpened = false; }
}

void PluginHost::retryFailed() { std::erase_if (entries, [] (auto& e) { return e.second.plugin == nullptr; }); }

std::vector<PluginHost::Change> PluginHost::collect (bool everything)
{
    std::vector<Change> changes;
    const double now = nowMs();
    for (auto& [id, e] : entries)
    {
        if (e.plugin == nullptr) continue;
        if (e.plugin->edits() != e.seenEdits) { e.seenEdits = e.plugin->edits(); e.changedAt = now; }
        const bool settled = e.changedAt > 0 && now - e.changedAt > kSettleMs && ! e.plugin->beingDragged();
        if (! everything && ! settled) continue;
        const bool announced = e.changedAt > 0;
        bool byUser = ! announced || e.changedAt - e.appliedAt > kAfterLoadMs;
        e.changedAt = 0;
        auto state = e.plugin->state();
        if (state == e.actual) continue;
        // Some plugins (Kontakt) never describe the same settings the same way twice. Without a word
        // from such a plugin, only a different amount of data counts as a change.
        if (! announced && e.plugin->state() != state) byUser = state.size() != e.actual.size();
        byUser = byUser && e.plugin->windowOpened;
        Change c { id, e.ref.name, e.ref.state, state, byUser };
        e.actual = std::move (state);
        e.ref.state = c.after;
        changes.push_back (std::move (c));
    }
    return changes;
}

bool PluginHost::latencyChanged()
{
    bool changed = false;
    for (auto& [id, e] : entries)
        if (e.plugin != nullptr && e.plugin->latency() != e.latency) { e.latency = e.plugin->latency(); changed = true; }
    return changed;
}
} // namespace son
