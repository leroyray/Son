#pragma once
#include "../Mixer/EffectPanel.h"
#include "../Mixer/EqualizerPanel.h"
#include "../Mixer/MixerPanel.h"
#include "../PianoRoll/PianoRollPanel.h"
#include "../Plugins/PluginWindows.h"
#include "../Playlist/PlaylistPanel.h"
#include "Bars.h"
#include "BrowserPanel.h"
#include "InstrumentPanel.h"
#include "RackPanel.h"

namespace son
{
/** Everything in the main window: the toolbar, the browser, the workspace with its windows, menus, shortcuts
    and dialogs. Things can be dragged from one window to another. */
class MainComponent final : public juce::Component, public juce::DragAndDropContainer, private Session::Listener
{
public:
    explicit MainComponent (Session&);
    ~MainComponent() override;
    void resized() override;
    bool keyPressed (const juce::KeyPress&) override;
    bool keyStateChanged (bool) override;
    /** Runs `next` once unsaved work is saved, discarded or absent. */
    void whenSafeToDiscard (std::function<void()> next);
    /** Shows unsaved work left behind by a crash, if there is any. */
    void offerRecovery();
    std::function<void()> onTitleChanged, onQuit;

    PlaylistPanel playlist;
    PianoRollPanel pianoRoll;
    RackPanel rack;
    InstrumentPanel instrument;
    MixerPanel mixer;
    EqualizerPanel equalizer;
    EffectPanel effect;
    BrowserPanel browser;
    Workspace workspace;
    TopBar topBar;
    PluginWindows pluginWindows;

private:
    struct Action { const char* menu; juce::String name; juce::KeyPress key; std::function<void()> run; };
    class Scanlines;
    class Overlay;
    class ExportBox;
    void projectChanged() override { if (onTitleChanged) onTitleChanged(); }
    void selectionChanged() override { if (onTitleChanged) onTitleChanged(); }
    void createActions();
    juce::PopupMenu menu (int index);
    void save (bool as, std::function<void()> next = {});
    void write (const juce::File&, const std::function<void()>& next);
    void showSessions();                                    // to open one
    void exportProject();
    void openDialog();
    [[nodiscard]] juce::var viewState() const;
    void restoreView (const juce::var&);
    void open (const juce::File&);
    void exportDialog (int bits, RenderRange, int repeats);
    void report (const juce::Result&);
    void showAudioSettings();
    void showPlugins();
    void showDialog (const juce::String& title, std::unique_ptr<juce::Component>, bool resizable);
    void applyTheme (int);
    void setTypingKeys (bool);
    void releaseTypedNotes();
    void showBrowser (bool);
    void openChannel();                                     // the selected one's sampler, synth or plugin window
    [[nodiscard]] TopBar::Actions toolbarActions();
    void toggleShortcuts();

    Session& session;
    Divider browserDivider { true };
    std::unique_ptr<Scanlines> scanlines;
    std::unique_ptr<Overlay> overlay;
    std::unique_ptr<ExportBox> exportBox;
    std::vector<Action> actions;
    std::unique_ptr<juce::FileChooser> chooser;
    juce::TooltipWindow tooltips { this, 900 };
    bool typingKeys = false;
    int octave = 5, browserWidth = 250;
    std::array<int, 32> typed {};
};
} // namespace son
