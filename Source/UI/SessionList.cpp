#include "SessionList.h"

namespace son
{
SessionList::SessionList (Session& s)
    : folder (s.sessionsFolder), entries (sessionFile::list (folder)),
      folderButton ("SHOW FOLDER", "Show the folder with the sessions", [this] { folder.createDirectory(); folder.startAsProcess(); }),
      browseButton ("BROWSE...", "Open a file from somewhere else", [this] { const auto next = onBrowse; close(); if (next) next(); }),
      openButton ("OPEN", "Open the selected session", [this] { open (list.getSelectedRow()); })
{
    for (auto* c : std::initializer_list<juce::Component*> { &list, &openButton, &browseButton, &folderButton }) addAndMakeVisible (c);
    list.setRowHeight (24);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    setSize (640, 380);
    list.updateContent();
    if (! entries.empty()) list.selectRow (0);
    openButton.setEnabled (! entries.empty());
}

void SessionList::close() { if (auto* dialog = findParentComponentOfClass<juce::DialogWindow>()) dialog->exitModalState (0); }

void SessionList::open (int row)
{
    if (row < 0 || row >= rowCount()) return;
    const auto file = entries[static_cast<std::size_t> (row)].file;
    const auto next = onOpen;
    close();
    if (next) next (file);
}

void SessionList::resized()
{
    auto r = getLocalBounds().reduced (12);
    r.removeFromTop (28);
    auto bottom = r.removeFromBottom (26);
    for (auto* b : { &openButton, &browseButton, &folderButton }) b->setBounds (bottom.removeFromRight (b->idealWidth()));
    r.removeFromBottom (8);
    list.setBounds (r);
}

void SessionList::paint (juce::Graphics& g)
{
    const auto& t = Theme::get();
    g.fillAll (t.panel);
    drawBold (g, entries.empty() ? "No sessions yet. Saving a project makes one." : "Open a session where you left it.", getLocalBounds().reduced (12).removeFromTop (20), t.text);
}

void SessionList::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (row < 0 || row >= rowCount()) return;
    const auto& t = Theme::get();
    const auto& entry = entries[static_cast<std::size_t> (row)];
    if (selected) { g.setColour (t.raised.interpolatedWith (t.accent, 0.13f)); g.fillRect (0, 1, w, h - 2); g.setColour (t.accent); g.drawRect (0, 1, w, h - 2); }
    drawText (g, entry.file.getFileNameWithoutExtension(), { 8, 0, w - 24 * kCellW, h }, selected ? t.text : t.dim);
    drawText (g, entry.saved.formatted ("%Y-%m-%d %H:%M"), { w - 22 * kCellW, 0, 21 * kCellW, h }, t.second, juce::Justification::centredRight);
}

juce::String SessionList::getNameForRow (int row)
{
    if (row < 0 || row >= rowCount()) return {};
    const auto& entry = entries[static_cast<std::size_t> (row)];
    return entry.file.getFileNameWithoutExtension() + ", " + entry.saved.toString (true, true, false);
}
} // namespace son
