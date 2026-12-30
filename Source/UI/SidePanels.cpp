#include "SidePanels.h"
#include "../Mixer/MixerOps.h"
#include "../Mixer/MixerPanel.h"
#include "Dragging.h"

namespace son
{
juce::PopupMenu patternMenu (Session& session, Id id)
{
    juce::PopupMenu m;
    const auto* p = session.project().findPattern (id);
    if (p == nullptr) return m;
    m.addItem ("Rename...", [&s = session, id]
    {
        const auto* now = s.project().findPattern (id);
        if (now != nullptr) askForText ("Rename pattern", juce::String::fromUTF8 (now->name.c_str()), [&s, id] (const juce::String& text)
        {
            s.store.edit ("Rename pattern", [&] (Project& x) { if (auto* pattern = x.editPattern (id)) pattern->name = text.toStdString(); });
        });
    });
    m.addSubMenu ("Colour", colourMenu (p->colour, [&s = session, id] (int c) { s.store.edit ("Pattern colour", [&] (Project& x) { if (auto* pattern = x.editPattern (id)) pattern->colour = c; }); }));
    m.addItem ("Clone", [&s = session, id] { Id made = 0; s.store.edit ("Clone pattern", [&] (Project& x) { made = clonePattern (x, id); }); s.selectPattern (made); });
    m.addItem ("Delete", session.project().patterns.size() > 1, false, [&s = session, id] { s.store.edit ("Delete pattern", [&] (Project& x) { removePattern (x, id); }); });
    return m;
}

void newPattern (Session& session)
{
    Id made = 0;
    session.store.edit ("New pattern", [&] (Project& p) { made = addPattern (p); });
    session.selectPattern (made);
}

PatternPanel::PatternPanel (Session& s) : session (s), addButton (Icon::plus, "New pattern", [this] { newPattern (session); projectChanged(); })
{
    setTitle ("Patterns");
    addButton.framed = false;
    addAndMakeVisible (list);
    addAndMakeVisible (addButton);
    list.setRowHeight (42);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    list.getViewport()->setScrollBarThickness (8);
    session.addListener (this);
    projectChanged();
}
PatternPanel::~PatternPanel() { session.removeListener (this); }

void PatternPanel::resized()
{
    auto r = getLocalBounds().withTrimmedRight (4);
    addButton.setBounds (r.removeFromTop (22).removeFromRight (24));
    list.setBounds (r);
}

const Pattern* PatternPanel::at (int row) const
{
    const auto& p = session.project().patterns;
    return row >= 0 && row < static_cast<int> (p.size()) ? &*p[static_cast<std::size_t> (row)] : nullptr;
}
int PatternPanel::getNumRows() { return static_cast<int> (session.project().patterns.size()); }
juce::String PatternPanel::getNameForRow (int row) { const auto* p = at (row); return p != nullptr ? juce::String::fromUTF8 (p->name.c_str()) : juce::String(); }

void PatternPanel::projectChanged()
{
    list.updateContent();
    for (int i = 0; i < getNumRows(); ++i)
        if (at (i)->id == session.pattern() && list.getSelectedRow() != i) list.selectRow (i);
    list.repaint();
}

void PatternPanel::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    const auto* p = at (row);
    if (p == nullptr) return;
    const auto& t = Theme::get();
    const auto colour = t.clip (p->colour);
    const auto r = juce::Rectangle<int> (0, 0, w, h).reduced (3, 3);
    if (selected) drawGlow (g, r, t.accent, 0.35f, 3);
    g.setColour (selected ? t.raised.interpolatedWith (t.accent, 0.09f) : t.panel.interpolatedWith (t.raised, 0.6f));
    g.fillRect (r);
    g.setColour (selected ? t.accent : t.line);
    g.drawRect (r);
    g.setColour (colour);
    g.fillRect (r.withWidth (3));
    const auto name = juce::String::fromUTF8 (p->name.c_str());
    const auto top = r.withTrimmedLeft (10).withTrimmedRight (4).withHeight (20);
    selected ? drawBold (g, name, top, t.text) : drawText (g, name, top, t.dim);

    // Its first sixteen steps.
    Characters hits, rests;
    for (int i = 0; i < 16; ++i)
    {
        const bool played = std::any_of (p->parts.begin(), p->parts.end(), [i] (auto& entry)
        {
            const auto& part = entry.second;
            if (part.usesNotes) return std::any_of (part.notes.begin(), part.notes.end(), [i] (auto& n) { return n.start / kStepTicks == i; });
            return i < static_cast<int> (part.steps.size()) && part.steps[static_cast<std::size_t> (i)].on;
        });
        (played ? hits : rests).add (played ? Glyph::eight : Glyph::dot, r.getX() + 10 + i * 7, r.getBottom() - 13);
    }
    rests.draw (g, t.second.withAlpha (0.7f));
    hits.draw (g, colour);
}

void PatternPanel::selectedRowsChanged (int row) { if (const auto* p = at (row)) session.selectPattern (p->id); }
void PatternPanel::listBoxItemClicked (int row, const juce::MouseEvent& e)
{
    const auto* p = at (row);
    if (p == nullptr) return;
    if (e.mods.isPopupMenu()) patternMenu (session, p->id).showMenuAsync (juce::PopupMenu::Options().withMousePosition());
    else session.selectPattern (p->id);             // also when it is selected already: it puts down a picked clip
}
void PatternPanel::listBoxItemDoubleClicked (int row, const juce::MouseEvent&) { if (at (row) != nullptr && onOpenPattern) onOpenPattern(); }

juce::var PatternPanel::getDragSourceDescription (const juce::SparseSet<int>& rows)
{
    const auto* p = rows.isEmpty() ? nullptr : at (rows[0]);
    return p != nullptr ? juce::var (Dragged { Dragged::Kind::pattern, juce::String (p->id) }.description()) : juce::var();
}

SideTab::SideTab (const juce::String& text, const juce::String& help, std::function<void()> action) : juce::Button (help), label (text)
{
    setTitle (help);
    setTooltip (help);
    onClick = std::move (action);
}

void SideTab::paintButton (juce::Graphics& g, bool over, bool)
{
    const auto& t = Theme::get();
    const auto r = getLocalBounds().reduced (1, 3);
    if (getToggleState())
    {
        drawGlow (g, r, t.accent, 0.35f, 2);
        g.setColour (t.accent);
        g.fillRect (r);
    }
    g.setFont (monoFont (6.6f));
    g.setColour (getToggleState() ? t.background : over ? t.text : t.dim);
    g.drawText (label, getLocalBounds(), juce::Justification::centred, false);
}

// ---- sounds ---------------------------------------------------------------

void routeSound (Session& session, Id sound, std::optional<Id> to)
{
    session.store.edit ("Audio clip route", [&] (Project& p)
    {
        auto* s = p.editSound (sound);
        if (s == nullptr) return;
        s->routed = to.has_value();
        s->mixerTrack = to.value_or (kMasterId);
    });
    if (to) session.selectMixerTrack (*to);
}

juce::PopupMenu soundRouteMenu (Session& session, Id id)
{
    juce::PopupMenu m;
    const auto* sound = session.project().findSound (id);
    if (sound == nullptr) return m;
    m.addItem ("By playlist track", true, ! sound->routed, [&s = session, id] { routeSound (s, id, {}); });
    m.addSeparator();
    const auto tracks = mixerTrackMenu (session.project(), sound->routed ? sound->mixerTrack : 0xffffffffu, [] (Id) { return true; }, [&s = session, id] (Id to) { routeSound (s, id, to); });
    for (juce::PopupMenu::MenuItemIterator i (tracks); i.next();) m.addItem (i.getItem());
    m.addSeparator();
    m.addItem ("New mixer track", [&s = session, id]
    {
        Id made = 0;
        s.store.edit ("Audio clip route", [&] (Project& p)
        {
            auto* x = p.editSound (id);
            if (x == nullptr) return;
            made = addMixerTrack (p, juce::File::createFileWithoutCheckingPath (juce::String::fromUTF8 (x->source.c_str())).getFileNameWithoutExtension().toStdString());
            x->routed = true;
            x->mixerTrack = made;
        });
        if (made != 0) s.selectMixerTrack (made);
    });
    return m;
}

SoundPanel::SoundPanel (Session& s) : session (s), addButton (Icon::plus, "Import audio clips", [this] { if (onImport) onImport(); })
{
    setTitle ("Audio clips");
    addButton.framed = false;
    addAndMakeVisible (list);
    addAndMakeVisible (addButton);
    list.setRowHeight (rowHeight);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    list.getViewport()->setScrollBarThickness (8);
    session.addListener (this);
    projectChanged();
}
SoundPanel::~SoundPanel() { session.removeListener (this); }

void SoundPanel::resized()
{
    auto r = getLocalBounds().withTrimmedRight (4);
    addButton.setBounds (r.removeFromTop (22).removeFromRight (24));
    list.setBounds (r);
}

void SoundPanel::paint (juce::Graphics& g)
{
    if (getNumRows() != 0) return;
    g.setFont (monoFont (6.6f));
    g.setColour (Theme::get().dim);
    g.drawFittedText ("Drop audio files on the playlist, or press +", 6, 28, getWidth() - 14, 60, juce::Justification::topLeft, 4, 1.0f);
}

const Sound* SoundPanel::at (int row) const
{
    const auto& all = session.project().sounds;
    return row >= 0 && row < static_cast<int> (all.size()) ? &all[static_cast<std::size_t> (row)] : nullptr;
}
juce::String SoundPanel::getNameForRow (int row) { const auto* s = at (row); return s != nullptr ? Session::soundName (s->source) + ", goes to " + routeName (*s) : juce::String(); }
juce::String SoundPanel::getTooltipForRow (int row)
{
    const auto* s = at (row);
    if (s == nullptr) return {};
    const auto& clips = *session.project().clips;
    const auto count = std::count_if (clips.begin(), clips.end(), [&] (auto& c) { return c.audio.source == s->source; });
    return Session::soundName (s->source) + ": " + (count == 0 ? juce::String ("not in the playlist") : juce::String (static_cast<int> (count)) + (count == 1 ? " clip" : " clips"))
         + ", " + (s->routed ? "mixer track " + routeName (*s) : juce::String ("mixer track chosen by the playlist track"));
}

juce::String SoundPanel::routeName (const Sound& s) const
{
    if (! s.routed) return "by track";
    const auto& mixer = session.project().mixer;
    for (std::size_t i = 0; i < mixer.size(); ++i)
        if (mixer[i]->id == s.mixerTrack) return (i == 0 ? juce::String() : juce::String (static_cast<int> (i)) + " ") + juce::String::fromUTF8 (mixer[i]->name.c_str());
    return {};
}

void SoundPanel::projectChanged()
{
    list.updateContent();
    list.repaint();
    repaint();
}

void SoundPanel::paintListBoxItem (int row, juce::Graphics& g, int w, int h, bool selected)
{
    const auto* s = at (row);
    if (s == nullptr) return;
    const auto& t = Theme::get();
    const auto& clips = *session.project().clips;
    const auto clip = std::find_if (clips.begin(), clips.end(), [&] (auto& c) { return c.audio.source == s->source; });
    const bool used = clip != clips.end();
    // Only sounds with clips are kept in memory, so the others show no wave.
    const auto sample = used ? session.samples.get (s->source) : nullptr;
    const bool missing = used && sample == nullptr && session.samples.status (s->source) == SampleLibrary::Status::missing;
    const auto colour = missing ? t.warn : used ? t.clip (clip->audio.colour) : t.dim;
    const auto r = juce::Rectangle<int> (0, 0, w, h).reduced (3, 3);
    if (selected) drawGlow (g, r, t.accent, 0.35f, 3);
    g.setColour (selected ? t.raised.interpolatedWith (t.accent, 0.09f) : t.panel.interpolatedWith (t.raised, 0.6f));
    g.fillRect (r);
    g.setColour (selected ? t.accent : t.line);
    g.drawRect (r);
    g.setColour (colour);
    g.fillRect (r.withWidth (3));
    drawText (g, (missing ? "missing: " : "") + Session::soundName (s->source), r.withTrimmedLeft (10).withTrimmedRight (4).withHeight (18), missing ? t.warn : used ? t.text : t.dim);

    const juce::Rectangle<int> wave (r.getX() + 9, r.getY() + 19, routeLeft - r.getX() - 14, 13);
    if (sample != nullptr && ! sample->peaks.empty())
    {
        std::vector<Column> bars;
        const auto count = sample->peaks.size(), width = static_cast<std::size_t> (wave.getWidth());
        for (std::size_t x = 0; x < width; ++x)
        {
            float low = 0, high = 0;
            for (auto k = x * count / width, end = std::max (k + 1, (x + 1) * count / width); k < std::min (end, count); ++k) { low = std::min (low, sample->peaks[k].low); high = std::max (high, sample->peaks[k].high); }
            const auto y = [&] (float v) { return static_cast<float> (wave.getCentreY()) - juce::jlimit (-1.0f, 1.0f, v) * static_cast<float> (wave.getHeight()) * 0.5f; };
            bars.push_back ({ y (high), y (low) });
        }
        drawWave (g, wave.getX(), static_cast<float> (wave.getCentreY()), bars, { colour, 1.0f, 0.4f, true });
    }
    const auto route = juce::Rectangle<int> (routeLeft, r.getY() + 18, r.getRight() - routeLeft - 4, 15);
    g.setColour (s->routed ? t.second.withAlpha (0.7f) : t.line);
    g.drawRect (route);
    g.setFont (monoFont (7.0f));
    g.setColour (s->routed ? t.text : t.dim);
    g.drawText (routeName (*s), route.withTrimmedLeft (4).withTrimmedRight (11), juce::Justification::centredLeft, true);
    for (int k = 0; k < 3; ++k) g.fillRect (route.getRight() - 9 + k, route.getCentreY() - 1 + k, 6 - 2 * k, 1);
}

void SoundPanel::listBoxItemClicked (int row, const juce::MouseEvent& e)
{
    const auto* s = at (row);
    if (s == nullptr) return;
    if (e.mods.isPopupMenu())
    {
        juce::PopupMenu m;
        m.addSubMenu ("Mixer track", soundRouteMenu (session, s->id));
        m.addItem ("Select its clips", [this, source = s->source] { if (onSelectClips) onSelectClips (source); });
        m.addItem ("Use another file...", [this, source = s->source] { if (onReplace) onReplace (source); });
        m.addSeparator();
        m.addItem ("Remove it and its clips", [&x = session, id = s->id] { x.store.edit ("Remove audio", [&] (Project& p) { removeSound (p, id); }); });
        m.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
    }
    else if (e.x >= routeLeft && e.y >= rowHeight / 2) soundRouteMenu (session, s->id).showMenuAsync (juce::PopupMenu::Options().withMousePosition());
    else session.preview (s->source);
}

juce::var SoundPanel::getDragSourceDescription (const juce::SparseSet<int>& rows)
{
    const auto* s = rows.isEmpty() ? nullptr : at (rows[0]);
    return s != nullptr ? juce::var (Dragged { Dragged::Kind::sound, juce::String::fromUTF8 (s->source.c_str()) }.description()) : juce::var();
}
} // namespace son
