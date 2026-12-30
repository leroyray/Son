#include "PluginWindows.h"
#include "PluginPresets.h"
#include "../UI/Controls.h"
#include "../Utilities/Platform.h"

namespace son
{
namespace
{
/** The plugin's own editor with a line of presets above it, the same for every plugin. */
class PresetFrame final : public juce::Component, private Session::Listener
{
public:
    PresetFrame (Session& s, Id id, juce::AudioProcessorEditor* e) : session (s), owner (id), editor (e)
    {
        name.edged = true;
        for (auto* b : std::initializer_list<juce::Component*> { &name, &back, &on, &store }) addAndMakeVisible (b);
        addAndMakeVisible (*editor);
        session.addListener (this);
        projectChanged();
        fit();
    }
    ~PresetFrame() override { session.removeListener (this); }
    [[nodiscard]] bool isResizable() const { return editor->isResizable(); }
    void paint (juce::Graphics& g) override { g.fillAll (Theme::get().background); }
    void resized() override
    {
        auto r = getLocalBounds();
        auto line = r.removeFromTop (kLine).reduced (4, 3);
        store.setBounds (line.removeFromRight (30).withTrimmedLeft (4));
        on.setBounds (line.removeFromRight (28).withTrimmedLeft (4));
        back.setBounds (line.removeFromRight (28).withTrimmedLeft (4));
        name.setBounds (line.removeFromLeft (std::min (line.getWidth(), 280)));
        if (fitting) return;
        const juce::ScopedValueSetter<bool> guard (fitting, true);
        if (editor->isResizable()) editor->setBounds (r);
        place();
    }
    void childBoundsChanged (juce::Component* c) override { if (c == editor.get() && ! fitting) fit(); }

private:
    static constexpr int kLine = 28, kNarrowest = 240;
    /** Takes the size that the editor wants. */
    void fit()
    {
        const juce::ScopedValueSetter<bool> guard (fitting, true);
        setSize (std::max (kNarrowest, editor->getWidth()), editor->getHeight() + kLine);
        place();
    }
    void place() { editor->setTopLeftPosition ((getWidth() - editor->getWidth()) / 2, kLine); }
    [[nodiscard]] juce::String current() const
    {
        const auto* ref = session.pluginRef (owner);
        return ref != nullptr ? juce::String::fromUTF8 (ref->preset.c_str()) : juce::String();
    }
    void projectChanged() override { const auto now = current(); name.setText (now.isNotEmpty() ? now : "PRESETS"); }
    void step (int by) { if (const auto r = session.stepPluginPreset (owner, by); r.failed()) session.setStatus (r.getErrorMessage()); }
    void showMenu()
    {
        juce::PopupMenu m;
        const auto now = current();
        const juce::Component::SafePointer<PresetFrame> safe (this);
        const auto files = session.pluginPresets (owner);
        if (files.isEmpty()) m.addItem ("No presets yet", false, false, {});
        for (auto& f : files)
            m.addItem (f.getFileNameWithoutExtension(), true, now == f.getFileNameWithoutExtension(), [safe, f]
            {
                if (safe == nullptr) return;
                if (const auto r = safe->session.loadPluginPreset (safe->owner, f); r.failed()) safe->session.setStatus (r.getErrorMessage());
            });
        m.addSeparator();
        m.addItem ("Save as...", [safe] { if (safe != nullptr) safe->askForName(); });
        if (const auto* ref = session.pluginRef (owner))
            m.addItem ("Show the folder", [folder = pluginPresets::folder (session.pluginPresetsFolder, *ref)] { folder.createDirectory(); folder.revealToUser(); });
        m.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (name));
    }
    void askForName()
    {
        askForText ("Save the preset as", current(), [safe = juce::Component::SafePointer<PresetFrame> (this)] (const juce::String& text)
        {
            if (safe == nullptr) return;
            const auto save = [safe, text]
            {
                if (safe == nullptr) return;
                if (const auto r = safe->session.savePluginPreset (safe->owner, text); r.failed()) safe->session.setStatus (r.getErrorMessage());
            };
            const auto* ref = safe->session.pluginRef (safe->owner);
            if (ref == nullptr || ! pluginPresets::fileFor (safe->session.pluginPresetsFolder, *ref, text).existsAsFile()) { save(); return; }
            juce::AlertWindow::showAsync (juce::MessageBoxOptions().withTitle ("Replace the preset \"" + text + "\"?").withMessage ("It has been saved before.").withButton ("Replace").withButton ("Cancel"), [save] (int button) { if (button == 1) save(); });
        });
    }

    Session& session;
    const Id owner;
    std::unique_ptr<juce::AudioProcessorEditor> editor;
    bool fitting = false;
    CharButton name { "PRESETS", "Plugin presets", [this] { showMenu(); } };
    IconButton back { Icon::left, "Previous plugin preset", [this] { step (-1); } }, on { Icon::right, "Next plugin preset", [this] { step (1); } },
               store { Icon::save, "Save as a plugin preset", [this] { askForName(); } };
};
}

class PluginWindows::Window final : public juce::DocumentWindow
{
public:
    Window (Session& session, Id owner, const juce::String& title, std::shared_ptr<PluginInstance> p, std::function<void()> onClose)
        : juce::DocumentWindow (title, Theme::get().background, juce::DocumentWindow::closeButton, false), plugin (std::move (p)), close (std::move (onClose))
    {
        setUsingNativeTitleBar (false);
        setTitleBarHeight (26);
        auto* editor = plugin->plugin().createEditorAndMakeActive();
        if (editor == nullptr) editor = new juce::GenericAudioProcessorEditor (plugin->plugin());
        auto* frame = new PresetFrame (session, owner, editor);
        setContentOwned (frame, true);
        setResizable (frame->isResizable(), false);
    }
    ~Window() override { clearContentComponent(); }  // the editor has to go before its plugin
    void closeButtonPressed() override { close(); }

private:
    std::shared_ptr<PluginInstance> plugin;
    std::function<void()> close;
};

PluginWindows::PluginWindows (Session& s, juce::Component& m) : session (s), main (m)
{
    session.openPluginWindow = [this] (Id owner) { open (owner); };
    session.plugins.onRemoved = [this] (Id owner) { close (owner); };
}
PluginWindows::~PluginWindows()
{
    session.openPluginWindow = {};
    session.plugins.onRemoved = {};
}

juce::Component* PluginWindows::find (Id owner) const
{
    const auto it = windows.find (owner);
    return it != windows.end() ? it->second.get() : nullptr;
}

void PluginWindows::close (Id owner)
{
    const auto it = windows.find (owner);
    if (it == windows.end()) return;
    places[owner] = it->second->getPosition();
    windows.erase (it);
}

void PluginWindows::open (Id owner)
{
    if (auto* there = find (owner)) { there->toFront (true); return; }
    const auto plugin = session.plugins.instance (owner);
    if (plugin == nullptr) return;

    const auto text = [] (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); };
    juce::String title = plugin->plugin().getName(), place;
    if (const auto* c = session.project().findChannel (owner)) place = text (c->name);
    for (auto& t : session.project().mixer) for (auto& s : t->slots) if (s.id == owner) place = text (t->name);
    if (place.isNotEmpty() && place != title) title += " - " + place;

    // The button that closes the window belongs to it, so let its click finish first.
    auto window = std::make_unique<Window> (session, owner, title, plugin, [weak = juce::WeakReference<PluginWindows> (this), owner]
    {
        juce::MessageManager::callAsync ([weak, owner] { if (weak != nullptr) weak->close (owner); });
    });
    if (main.getPeer() != nullptr)                   // no windows in tests that have none themselves
    {
        window->addToDesktop();
        platform::keepInFrontOf (*window, main);
        if (const auto it = places.find (owner); it != places.end()) window->setTopLeftPosition (it->second);
        else window->centreAroundComponent (&main, window->getWidth(), window->getHeight());
        window->setVisible (true);
        window->toFront (true);
    }
    windows[owner] = std::move (window);
    session.plugins.windowOpened (owner);
}
} // namespace son
