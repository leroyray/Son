#include "EffectPresets.h"
#include "../Project/ProjectFile.h"
#include "../UI/Controls.h"
#include "EqualizerPanel.h"

namespace son::effectPresetFiles
{
namespace
{
juce::File folder (const Session& s, EffectType type) { return s.effectPresetsFolder.getChildFile (effectInfo (type).name); }

/** What the menu does later acts on the same effect, unless its window is gone by then. */
struct Aim
{
    Session& session;
    Id track, slot;
    juce::Component::SafePointer<juce::Component> window;
    [[nodiscard]] const EffectSlot* effect() const { return window != nullptr ? findEffect (session.project(), track, slot) : nullptr; }
    void say (const juce::Result& r) const { if (r.failed()) session.setStatus (r.getErrorMessage()); }
    void start (const EffectPreset* preset) const
    {
        if (effect() == nullptr) return;
        session.store.edit ("Effect preset", [this, preset] (Project& p)
        {
            auto& x = *findEffect (p, track, slot);
            x.values = defaultValues (x.type);
            x.mix = preset != nullptr && preset->mix >= 0 ? preset->mix : effectInfo (x.type).mix;
            if (preset != nullptr) for (auto& v : preset->values) x.values[static_cast<std::size_t> (v.index)] = v.value;
        });
    }
};
}

juce::Array<juce::File> list (const Session& s, EffectType type)
{
    auto files = folder (s, type).findChildFiles (juce::File::findFiles, false, juce::String ("*") + extension);
    files.sort();
    return files;
}

juce::File fileFor (const Session& s, EffectType type, const juce::String& name)
{
    const auto legal = juce::File::createLegalFileName (name).trim();
    return legal.isEmpty() ? juce::File() : folder (s, type).getChildFile (legal + extension);
}

juce::Result save (Session& s, Id track, Id slot, const juce::String& name)
{
    const auto* x = findEffect (std::as_const (s).project(), track, slot);
    if (x == nullptr || x->type == EffectType::plugin) return juce::Result::fail ("There is no effect to save.");
    const auto file = fileFor (s, x->type, name);
    if (file == juce::File()) return juce::Result::fail ("This name cannot be used for a file.");
    if (const auto r = file.getParentDirectory().createDirectory(); r.failed()) return r;
    if (const auto r = projectFile::saveEffect (*x, file); r.failed()) return r;
    s.setStatus ("saved preset " + file.getFileNameWithoutExtension());
    return juce::Result::ok();
}

juce::Result load (Session& s, Id track, Id slot, const juce::File& file)
{
    const auto* x = findEffect (std::as_const (s).project(), track, slot);
    if (x == nullptr || x->type == EffectType::plugin) return juce::Result::fail ("There is no effect to load this into.");
    auto wanted = *x;
    if (const auto r = projectFile::loadEffect (file, wanted); r.failed()) return r;
    const auto name = file.getFileNameWithoutExtension();
    s.store.edit ("Preset " + name.toStdString(), [&] (Project& p) { if (auto* there = findEffect (p, track, slot)) *there = wanted; });
    s.setStatus ("preset " + name);
    return juce::Result::ok();
}

juce::PopupMenu menu (Session& s, Id track, Id slot, juce::Component& target)
{
    juce::PopupMenu m;
    const Aim aim { s, track, slot, &target };
    const auto* x = aim.effect();
    if (x == nullptr) return m;
    const auto type = x->type;
    m.addItem ("Default", [aim] { aim.start (nullptr); });
    for (auto& p : effectPresets (type)) m.addItem (p.name, [aim, &p] { aim.start (&p); });
    m.addSectionHeader ("yours");
    for (auto& f : list (s, type))
        m.addItem (f.getFileNameWithoutExtension(), [aim, f] { if (aim.effect() != nullptr) aim.say (load (aim.session, aim.track, aim.slot, f)); });
    m.addItem ("Save as...", [aim, type]
    {
        if (aim.effect() == nullptr) return;
        askForPresetName ({}, [aim, type] (const juce::String& name) { return aim.window != nullptr && fileFor (aim.session, type, name).existsAsFile(); },
                          [aim] (const juce::String& name) { if (aim.effect() != nullptr) aim.say (save (aim.session, aim.track, aim.slot, name)); });
    });
    m.addItem ("Show the folder", [there = folder (s, type)] { there.createDirectory(); there.revealToUser(); });
    return m;
}
} // namespace son::effectPresetFiles
