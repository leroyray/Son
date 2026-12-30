#include "PluginBrowser.h"

namespace son
{
juce::PopupMenu pluginMenu (const Session& session, bool instruments, std::function<void (juce::PluginDescription)> choose)
{
    const auto plugins = session.catalog.plugins (instruments);
    juce::PopupMenu m;
    if (plugins.size() <= 20)
    {
        for (auto& d : plugins) m.addItem (d.name, [choose, d] { choose (d); });
        return m;
    }
    std::map<juce::String, juce::PopupMenu> makers;
    for (auto& d : plugins) makers[d.manufacturerName.isEmpty() ? juce::String ("Other") : d.manufacturerName].addItem (d.name, [choose, d] { choose (d); });
    for (auto& [maker, menu] : makers) m.addSubMenu (maker, menu);
    return m;
}

PluginBrowser::PluginBrowser (Session& s)
    : session (s), addButton ("ADD", "Add the selected plugin", [this] { use (list.getSelectedRow()); }),
      scanButton ("SCAN", "Look for new plugins", [this] { if (session.catalog.isScanning()) session.catalog.cancelScan(); else session.catalog.scan (false); }),
      rescanButton ("RESCAN ALL", "Check every plugin again", [this] { session.catalog.scan (true); }),
      folderButton ("+FOLDER", "Add a folder to search", [this] { addFolder(); })
{
    for (auto* c : std::initializer_list<juce::Component*> { &search, &list, &addButton, &scanButton, &rescanButton, &folderButton }) addAndMakeVisible (c);
    const auto& t = Theme::get();
    search.setTitle ("Search plugins");
    search.setFont (monoFont());
    search.setTextToShowWhenEmpty ("search by name or maker", t.dim);
    search.setColour (juce::TextEditor::backgroundColourId, t.background);
    search.setColour (juce::TextEditor::outlineColourId, t.line);
    search.setColour (juce::TextEditor::focusedOutlineColourId, t.accent);
    search.onTextChange = [this] { refresh(); };
    list.setRowHeight (24);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    session.addListener (this);
    refresh();
    setSize (720, 480);
    startTimerHz (8);
}
PluginBrowser::~PluginBrowser() { session.removeListener (this); }

void PluginBrowser::refresh()
{
    const auto chosen = list.getSelectedRow() >= 0 && list.getSelectedRow() < rowCount() ? rows[static_cast<std::size_t> (list.getSelectedRow())].name : juce::String();
    const auto wanted = search.getText().trim();
    rows.clear();
    for (auto& f : session.catalog.files())
    {
        if (f.problem.isNotEmpty()) rows.push_back ({ juce::File (f.path).getFileNameWithoutExtension(), {}, "BLOCKED", f.problem, f.path, {} });
        else for (auto& d : f.types) rows.push_back ({ d.name, d.manufacturerName, d.isInstrument ? "INSTRUMENT" : "EFFECT", {}, f.path, d });
    }
    if (wanted.isNotEmpty()) std::erase_if (rows, [&] (auto& r) { return ! r.name.containsIgnoreCase (wanted) && ! r.maker.containsIgnoreCase (wanted); });
    std::sort (rows.begin(), rows.end(), [] (auto& a, auto& b) { return a.name.compareNatural (b.name) < 0; });
    list.updateContent();
    const auto again = std::find_if (rows.begin(), rows.end(), [&] (auto& r) { return r.name == chosen; });
    if (again != rows.end()) list.selectRow (static_cast<int> (again - rows.begin()));
    list.repaint();
    updateButtons();
    repaint();
}

void PluginBrowser::updateButtons()
{
    const int row = list.getSelectedRow();
    const bool any = row >= 0 && row < rowCount();
    addButton.setEnabled (any);
    addButton.setText (any && ! rows[static_cast<std::size_t> (row)].plugin ? "TRY AGAIN" : "ADD");
    scanButton.setText (session.catalog.isScanning() ? "CANCEL" : "SCAN");
    rescanButton.setEnabled (! session.catalog.isScanning());
    folderButton.setEnabled (! session.catalog.isScanning());
    resized();
}

void PluginBrowser::timerCallback() { updateButtons(); repaint (getLocalBounds().removeFromBottom (30)); }

void PluginBrowser::resized()
{
    auto r = getLocalBounds().reduced (12);
    auto top = r.removeFromTop (26);
    for (auto* b : { &folderButton, &rescanButton, &scanButton }) b->setBounds (top.removeFromRight (b->idealWidth()));
    top.removeFromRight (8);
    search.setBounds (top);
    r.removeFromTop (8);
    auto bottom = r.removeFromBottom (26);
    addButton.setBounds (bottom.removeFromRight (addButton.idealWidth()));
    list.setBounds (r.withTrimmedBottom (6));
}

void PluginBrowser::paint (juce::Graphics& g)
{
    const auto& t = Theme::get();
    g.fillAll (t.panel);
    if (rows.empty())
        drawText (g, session.catalog.isScanning() ? "Checking plugins one at a time. This can take a few minutes." : session.catalog.isEmpty() ? "No plugins yet. Press SCAN to look for VST3 plugins." : "Nothing matches.",
                  list.getBounds(), t.dim, juce::Justification::centred);
    const int row = list.getSelectedRow();
    const auto text = session.catalog.isScanning() ? session.catalog.progress()
                    : row >= 0 && row < rowCount() ? (rows[static_cast<std::size_t> (row)].problem.isNotEmpty() ? rows[static_cast<std::size_t> (row)].problem : rows[static_cast<std::size_t> (row)].path)
                                                   : juce::String();
    drawText (g, text, getLocalBounds().reduced (12).removeFromBottom (26).withTrimmedRight (addButton.getWidth() + 8), t.dim);
}

void PluginBrowser::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (row < 0 || row >= rowCount()) return;
    const auto& t = Theme::get();
    const auto& r = rows[static_cast<std::size_t> (row)];
    if (selected) { g.setColour (t.raised.interpolatedWith (t.accent, 0.13f)); g.fillRect (0, 1, w, h - 2); g.setColour (t.accent); g.drawRect (0, 1, w, h - 2); }
    const bool bad = r.problem.isNotEmpty();
    drawText (g, r.name, { 8, 0, w / 2 - 16, h }, bad ? t.dim : t.text);
    drawText (g, bad ? r.problem : r.maker, { w / 2, 0, w / 2 - 12 * kCellW, h }, t.dim);
    drawText (g, r.kind, { w - 11 * kCellW, 0, 10 * kCellW, h }, bad ? t.warn : r.kind == "EFFECT" ? t.second : t.accent, juce::Justification::centredRight);
}

juce::String PluginBrowser::getNameForRow (int row) { const auto& r = rows[static_cast<std::size_t> (row)]; return r.name + ", " + r.kind.toLowerCase(); }
juce::String PluginBrowser::getTooltipForRow (int row) { return row >= 0 && row < rowCount() ? rows[static_cast<std::size_t> (row)].problem : juce::String(); }

void PluginBrowser::use (int index)
{
    if (index < 0 || index >= rowCount()) return;
    const auto row = rows[static_cast<std::size_t> (index)];
    if (! row.plugin) { session.catalog.unblock (row.path); return; }
    // The dialog blocks other windows, and the plugin is about to open one.
    if (auto* dialog = findParentComponentOfClass<juce::DialogWindow>()) dialog->exitModalState (0);
    usePlugin (session, *row.plugin);
}

void usePlugin (Session& session, const juce::PluginDescription& plugin)
{
    if (plugin.isInstrument) { session.addPluginChannel (plugin); return; }
    const auto* track = session.project().findMixerTrack (session.mixerTrack());
    if (track == nullptr) return;
    const auto free = std::find_if (track->slots.begin(), track->slots.end(), [] (auto& s) { return s.type == EffectType::none; });
    const auto name = juce::String::fromUTF8 (track->name.c_str());
    if (free == track->slots.end()) { session.setStatus ("all ten effect slots of " + name + " are in use"); return; }
    const int slot = static_cast<int> (free - track->slots.begin());
    session.setStatus (plugin.name + " added to slot " + juce::String (slot + 1) + " of " + name);
    session.addPluginEffect (track->id, slot, plugin);
}

void PluginBrowser::addFolder()
{
    chooser = std::make_unique<juce::FileChooser> ("Add a folder with VST3 plugins");
    chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this] (const juce::FileChooser& c)
    {
        if (c.getResult().isDirectory()) session.catalog.addFolder (c.getResult());
    });
}
} // namespace son
