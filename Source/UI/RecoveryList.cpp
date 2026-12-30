#include "RecoveryList.h"

namespace son
{
RecoveryList::RecoveryList (Session& s)
    : session (s), laterButton ("LATER", "Decide later", [this] { close(); }),
      discardButton ("DISCARD...", "Delete the selected copy", [this] { discard (list.getSelectedRow()); }),
      recoverButton ("RECOVER", "Open the selected copy", [this] { recover (list.getSelectedRow()); })
{
    for (auto* c : std::initializer_list<juce::Component*> { &list, &recoverButton, &discardButton, &laterButton }) addAndMakeVisible (c);
    list.setRowHeight (24);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    setSize (640, 280);
    refresh();
}

void RecoveryList::refresh()
{
    copies = session.recovery.left();
    list.updateContent();
    if (! copies.empty()) list.selectRow (juce::jlimit (0, rowCount() - 1, list.getSelectedRow()));
    recoverButton.setEnabled (! copies.empty());
    discardButton.setEnabled (! copies.empty());
    repaint();
}

void RecoveryList::close() { if (auto* dialog = findParentComponentOfClass<juce::DialogWindow>()) dialog->exitModalState (0); }

void RecoveryList::recover (int row)
{
    if (row < 0 || row >= rowCount()) return;
    const auto id = copies[static_cast<std::size_t> (row)].id;
    const auto next = onRecover;
    close();
    if (next) next (id);
}

void RecoveryList::discard (int row)
{
    if (row < 0 || row >= rowCount()) return;
    const auto& copy = copies[static_cast<std::size_t> (row)];
    juce::AlertWindow::showAsync (juce::MessageBoxOptions().withTitle ("Delete this copy?")
                                      .withMessage ("The unsaved work in \"" + copy.title + "\" from " + copy.saved.toString (true, true, false, true) + " will be gone for good.")
                                      .withButton ("Delete").withButton ("Cancel"),
        [safe = juce::Component::SafePointer (this), id = copy.id] (int choice) { if (choice == 1 && safe != nullptr) safe->discardNow (id); });
}

void RecoveryList::discardNow (const juce::String& id)
{
    session.recovery.remove (id);
    refresh();
    if (copies.empty()) close();
}

void RecoveryList::resized()
{
    auto r = getLocalBounds().reduced (12);
    r.removeFromTop (48);
    auto bottom = r.removeFromBottom (26);
    for (auto* b : { &recoverButton, &discardButton, &laterButton }) b->setBounds (bottom.removeFromRight (b->idealWidth()));
    r.removeFromBottom (28);
    list.setBounds (r);
}

void RecoveryList::paint (juce::Graphics& g)
{
    const auto& t = Theme::get();
    g.fillAll (t.panel);
    auto r = getLocalBounds().reduced (12);
    drawBold (g, "Son did not close normally and kept a copy of unsaved work.", r.removeFromTop (20), t.text);
    drawText (g, "Your saved projects have not been changed.", r.removeFromTop (20), t.dim);
    r.removeFromBottom (26);
    const int row = list.getSelectedRow();
    if (row < 0 || row >= rowCount()) return;
    const auto& copy = copies[static_cast<std::size_t> (row)];
    const bool older = Session::savedSince (copy);
    drawText (g, older ? "The project was saved after this copy, so it opens as a new, untitled one." : copy.project == juce::File() ? "Never saved as a project." : copy.project.getFullPathName(),
              r.removeFromBottom (24), older ? t.warn : t.dim);
}

void RecoveryList::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    if (row < 0 || row >= rowCount()) return;
    const auto& t = Theme::get();
    const auto& copy = copies[static_cast<std::size_t> (row)];
    if (selected) { g.setColour (t.raised.interpolatedWith (t.accent, 0.13f)); g.fillRect (0, 1, w, h - 2); g.setColour (t.accent); g.drawRect (0, 1, w, h - 2); }
    drawText (g, copy.title, { 8, 0, w - 24 * kCellW, h }, selected ? t.text : t.dim);
    drawText (g, copy.saved.formatted ("%Y-%m-%d %H:%M"), { w - 22 * kCellW, 0, 21 * kCellW, h }, t.second, juce::Justification::centredRight);
}

juce::String RecoveryList::getNameForRow (int row)
{
    if (row < 0 || row >= rowCount()) return {};
    const auto& copy = copies[static_cast<std::size_t> (row)];
    return copy.title + ", " + copy.saved.toString (true, true, false);
}
} // namespace son
