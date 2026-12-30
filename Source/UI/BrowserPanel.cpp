#include "BrowserPanel.h"
#include "../Plugins/PluginBrowser.h"
#include "../Project/ProjectFile.h"
#include "Dragging.h"
#include "SidePanels.h"

namespace son
{
namespace
{
constexpr int kHeader = 28, kTabs = 26, kInfo = 116, kSearch = 28;
constexpr std::size_t kMostFound = 500;
constexpr std::array<const char*, 5> kTabNames { "ALL", "PROJECT", "PLUGINS", "SOUNDS", "STARRED" };
constexpr std::array<const char*, 6> kDrums { "builtin:kick", "builtin:snare", "builtin:clap", "builtin:hat", "builtin:openhat", "builtin:808" };

juce::String utf8 (const std::string& s) { return juce::String::fromUTF8 (s.c_str()); }
juce::File special (juce::File::SpecialLocationType t) { return juce::File::getSpecialLocation (t); }
bool matches (const juce::String& name, const juce::StringArray& wildcards)
{
    return std::any_of (wildcards.begin(), wildcards.end(), [&] (auto& w) { return name.matchesWildcard (w, true); });
}
Icon iconOf (BrowserPanel::Kind k)
{
    using K = BrowserPanel::Kind;
    switch (k)
    {
        case K::group: return Icon::browser;
        case K::folder: return Icon::folder;
        case K::sound: return Icon::sound;
        case K::project: return Icon::file;
        case K::plugin: return Icon::plugin;
        case K::pattern: return Icon::pattern;
        case K::channel: return Icon::sampler;
        case K::note: break;
    }
    return Icon::none;
}
constexpr const char* kProjects = ".sonproj;.sonsession";
}

BrowserPanel::BrowserPanel (Session& s)
    : session (s), wildcards (juce::StringArray::fromTokens (s.samples.wildcard(), ";", {})),
      addButton (Icon::plus, "Add a folder to the browser"), refreshButton (Icon::refresh, "Read the folders again", [this] { folders.clear(); rebuild(); }),
      hearButton (Icon::speaker, "Play sounds when they are clicked"), closeButton (Icon::close, "Hide the browser", [this] { if (onClose) onClose(); })
{
    setTitle ("Browser");
    for (auto* e : { projectFile::extension, sessionFile::extension }) wildcards.add (juce::String ("*") + e);
    own = juce::StringArray::fromLines (session.settings->getValue ("browserFolders"));
    starred = juce::StringArray::fromLines (session.settings->getValue ("browserStarred"));
    for (auto* a : { &own, &starred }) a->removeEmptyStrings();
    open = { "g:project", "g:patterns", "g:drums", "g:folders", "g:instruments", "g:effects" };
    addButton.onClick = [this]
    {
        chooser = std::make_unique<juce::FileChooser> ("Add a folder with sounds");
        chooser->launchAsync (juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [this] (const juce::FileChooser& c) { if (c.getResult().isDirectory()) addFolder (c.getResult()); });
    };
    hearButton.setToggleState (session.settings->getBoolValue ("browserPreview", true), juce::dontSendNotification);
    hearButton.onColour = [] { return Theme::get().second; };
    hearButton.onClick = [this]
    {
        hearButton.setToggleState (! hearButton.getToggleState(), juce::dontSendNotification);
        session.settings->setValue ("browserPreview", hearButton.getToggleState());
        if (! hearButton.getToggleState()) session.stopPreview();
    };
    for (auto* b : { &addButton, &refreshButton, &hearButton, &closeButton }) { b->framed = false; addAndMakeVisible (b); }
    list.setRowHeight (21);
    list.setColour (juce::ListBox::backgroundColourId, juce::Colours::transparentBlack);
    list.getViewport()->setScrollBarThickness (10);
    addAndMakeVisible (list);
    searchBox.setTitle ("Search sounds, patterns and plugins");
    searchBox.setFont (monoFont());
    searchBox.setTextToShowWhenEmpty ("search", Theme::get().dim);
    searchBox.onTextChange = [this] { search (searchBox.getText()); };
    searchBox.onEscapeKey = [this] { searchBox.setText ({}); list.grabKeyboardFocus(); };
    addAndMakeVisible (searchBox);
    session.addListener (this);
    showTab (static_cast<Tab> (juce::jlimit (0, 4, session.settings->getIntValue ("browserTab", 0))));
    startTimerHz (20);
}

BrowserPanel::~BrowserPanel()
{
    liveSearch->store (0xffffffffu);
    session.removeListener (this);
    pool.removeAllJobs (true, 10000);
}

void BrowserPanel::showTab (Tab t)
{
    tab = t;
    session.settings->setValue ("browserTab", static_cast<int> (t));
    list.getViewport()->setViewPosition (0, 0);
    rebuild();
    repaint();
}

// ---- What is listed -------------------------------------------------------

bool BrowserPanel::usable (const juce::File& f) const { return matches (f.getFileName(), wildcards); }

void BrowserPanel::request (const juce::File& folder)
{
    const auto path = folder.getFullPathName();
    folders[path] = {};
    ++listing;
    pool.addJob ([this, folder, path, wanted = wildcards, weak = juce::WeakReference<BrowserPanel> (this)]
    {
        Folder result;
        for (const auto& entry : juce::RangedDirectoryIterator (folder, false, "*", juce::File::findFilesAndDirectories | juce::File::ignoreHiddenFiles))
        {
            if (juce::ThreadPoolJob::getCurrentThreadPoolJob()->shouldExit()) return;
            const auto f = entry.getFile();
            if (entry.isDirectory()) { if (! f.getFileName().startsWithChar ('.') && ! f.getFileName().startsWithChar ('$')) result.folders.push_back (f); }
            else if (matches (f.getFileName(), wanted)) result.files.push_back (f);
        }
        const auto byName = [] (const juce::File& a, const juce::File& b) { return a.getFileName().compareNatural (b.getFileName()) < 0; };
        std::sort (result.folders.begin(), result.folders.end(), byName);
        std::sort (result.files.begin(), result.files.end(), byName);
        result.ready = true;
        juce::MessageManager::callAsync ([weak, path, result = std::move (result)]() mutable
        {
            if (weak == nullptr) return;
            --weak->listing;
            weak->folders[path] = std::move (result);
            weak->rebuild();
        });
    });
}

void BrowserPanel::addTo (std::vector<Row>& to, const juce::File& f, const juce::String& name, int depth)
{
    const auto path = f.getFullPathName();
    if (! f.isDirectory())
    {
        const bool project = f.hasFileExtension (kProjects);
        to.push_back ({ project ? Kind::project : Kind::sound, name, path, depth, false, false, path });
        return;
    }
    const bool isOpen = open.contains (path);
    to.push_back ({ Kind::folder, name, path, depth, true, isOpen, path });
    if (! isOpen) return;
    const auto it = folders.find (path);
    if (it == folders.end()) request (f);
    if (it == folders.end() || ! it->second.ready) { to.push_back ({ Kind::note, "reading...", path + "|note", depth + 1 }); return; }
    // The folder is known by now, so nothing here touches the disk again.
    for (auto& sub : it->second.folders)
    {
        const auto subPath = sub.getFullPathName();
        if (open.contains (subPath)) addTo (to, sub, sub.getFileName(), depth + 1);
        else to.push_back ({ Kind::folder, sub.getFileName(), subPath, depth + 1, true, false, subPath });
    }
    for (auto& file : it->second.files)
    {
        const bool project = file.hasFileExtension (kProjects);
        to.push_back ({ project ? Kind::project : Kind::sound, project ? file.getFileNameWithoutExtension() : file.getFileName(), file.getFullPathName(), depth + 1, false, false, file.getFullPathName() });
    }
    if (it->second.folders.empty() && it->second.files.empty()) to.push_back ({ Kind::note, "no sounds here", path + "|note", depth + 1 });
}

void BrowserPanel::rebuild()
{
    const auto* chosen = row (list.getSelectedRow());
    const auto key = chosen != nullptr ? chosen->key : juce::String();
    std::vector<Row> next;
    const auto& p = session.project();
    const auto group = [&] (const char* id, const juce::String& name, int depth) { const bool isOpen = open.contains (id); next.push_back ({ Kind::group, name, id, depth, true, isOpen }); return isOpen; };

    const auto addProject = [&] (int depth)
    {
        if (group ("g:patterns", "Patterns", depth))
            for (auto& x : p.patterns) next.push_back ({ Kind::pattern, utf8 (x->name), "p:" + juce::String (x->id), depth + 1, false, false, {}, x->id });
        if (group ("g:channels", "Channels", depth))
            for (auto& x : p.channels) next.push_back ({ Kind::channel, utf8 (x->name), "c:" + juce::String (x->id), depth + 1, false, false, {}, x->id });
        if (group ("g:used", "Sounds in use", depth))
        {
            std::set<std::string> used;
            for (auto& x : p.channels) if (x->type == ChannelType::sampler && ! x->sampler.source.empty()) used.insert (x->sampler.source);
            for (auto& x : p.channels) if (x->type == ChannelType::synth && ! x->synth.sample.empty()) used.insert (x->synth.sample);
            for (auto& x : *p.clips) if (x.isAudio()) used.insert (x.audio.source);
            for (auto& x : used) next.push_back ({ Kind::sound, Session::soundName (x), "u:" + utf8 (x), depth + 1, false, false, utf8 (x) });
        }
        if (group ("g:recent", "Recent projects", depth))
            for (auto& x : session.recentFiles.getAllFilenames()) next.push_back ({ Kind::project, juce::File (x).getFileNameWithoutExtension(), "r:" + x, depth + 1, false, false, x });
    };
    const auto addPlugins = [&] (int depth)
    {
        for (bool instruments : { true, false })
        {
            if (! group (instruments ? "g:instruments" : "g:effects", instruments ? "Instruments" : "Effects", depth)) continue;
            const auto all = session.catalog.plugins (instruments);
            for (auto& d : all) next.push_back ({ Kind::plugin, d.name, "v:" + d.createIdentifierString(), depth + 1, false, false, d.fileOrIdentifier, 0, d });
            if (all.empty()) next.push_back ({ Kind::note, "none found yet; press F4 to scan", juce::String (instruments ? "i" : "e") + "|note", depth + 1 });
        }
    };
    const auto addSounds = [&] (int depth)
    {
        if (group ("g:drums", "Built-in drums", depth))
            for (auto* d : kDrums) next.push_back ({ Kind::sound, Session::soundName (d), d, depth + 1, false, false, d });
        for (auto& f : own) addTo (next, juce::File (f), juce::File (f).getFileName().isEmpty() ? f : juce::File (f).getFileName(), depth);
        addTo (next, special (juce::File::userMusicDirectory), "Music", depth);
        addTo (next, special (juce::File::userHomeDirectory).getChildFile ("Downloads"), "Downloads", depth);
        addTo (next, special (juce::File::userDesktopDirectory), "Desktop", depth);
        addTo (next, special (juce::File::userDocumentsDirectory), "Documents", depth);
        if (group ("g:drives", "This computer", depth))
        {
            juce::Array<juce::File> drives;
            juce::File::findFileSystemRoots (drives);
            for (auto& d : drives)
            {
                // Not asked whether it is there: a drive that has gone to sleep takes seconds to answer.
                const auto path = d.getFullPathName();
                if (open.contains (path)) addTo (next, d, path, depth + 1);
                else next.push_back ({ Kind::folder, path, path, depth + 1, true, false, path });
            }
        }
    };

    if (wanted.isNotEmpty())
    {
        const auto fits = [&] (const juce::String& name) { return name.containsIgnoreCase (wanted); };
        for (auto& x : p.patterns) if (fits (utf8 (x->name))) next.push_back ({ Kind::pattern, utf8 (x->name), "p:" + juce::String (x->id), 0, false, false, {}, x->id });
        for (auto& x : p.channels) if (fits (utf8 (x->name))) next.push_back ({ Kind::channel, utf8 (x->name), "c:" + juce::String (x->id), 0, false, false, {}, x->id });
        for (auto* d : kDrums) if (fits (Session::soundName (d))) next.push_back ({ Kind::sound, Session::soundName (d), d, 0, false, false, d });
        for (bool instruments : { true, false }) for (auto& d : session.catalog.plugins (instruments)) if (fits (d.name)) next.push_back ({ Kind::plugin, d.name, "v:" + d.createIdentifierString(), 0, false, false, d.fileOrIdentifier, 0, d });
        next.insert (next.end(), found.begin(), found.end());
        if (searching) next.push_back ({ Kind::note, "searching...", "s|note" });
        else if (next.empty()) next.push_back ({ Kind::note, "nothing found in your sound folders", "s|note" });
        else if (found.size() >= kMostFound) next.push_back ({ Kind::note, "and more; type more letters", "s|note" });
    }
    else switch (tab)
    {
        case Tab::all:
            if (group ("g:project", "Current project", 0)) addProject (1);
            if (group ("g:plugins", "Plugins", 0)) addPlugins (1);
            addSounds (0);
            break;
        case Tab::project: addProject (0); break;
        case Tab::plugins: addPlugins (0); break;
        case Tab::sounds: addSounds (0); break;
        case Tab::starred:
            for (auto& path : starred)
                if (path.startsWith ("builtin:")) next.push_back ({ Kind::sound, Session::soundName (path.toStdString()), "*" + path, 0, false, false, path });
                else addTo (next, juce::File (path), juce::File (path).getFileName(), 0);
            if (starred.isEmpty()) next.push_back ({ Kind::note, "right-click a sound or folder to star it", "x|note" });
            break;
    }
    rows = std::move (next);
    list.updateContent();
    int at = -1;
    if (key.isNotEmpty()) for (int i = 0; i < getNumRowsNow(); ++i) if (rows[static_cast<std::size_t> (i)].key == key) at = i;
    if (at < 0) list.deselectAllRows();
    else if (at != list.getSelectedRow())
    {
        const auto view = list.getViewport()->getViewPosition();
        juce::SparseSet<int> only;
        only.addRange ({ at, at + 1 });
        list.setSelectedRows (only, juce::dontSendNotification);
        list.getViewport()->setViewPosition (view);
    }
    list.repaint();
}

std::vector<juce::File> BrowserPanel::searchedFolders() const
{
    std::vector<juce::File> all;
    const auto add = [&] (const juce::File& f)
    {
        if (f == juce::File() || std::any_of (all.begin(), all.end(), [&] (auto& x) { return x == f || f.isAChildOf (x); })) return;
        std::erase_if (all, [&] (auto& x) { return x.isAChildOf (f); });
        all.push_back (f);
    };
    for (auto& f : own) add (juce::File (f));
    for (auto& f : starred) if (juce::File::isAbsolutePath (f) && ! usable (juce::File (f))) add (juce::File (f));
    for (auto t : { juce::File::userMusicDirectory, juce::File::userDesktopDirectory, juce::File::userDocumentsDirectory }) add (special (t));
    add (special (juce::File::userHomeDirectory).getChildFile ("Downloads"));
    return all;
}

void BrowserPanel::search (const juce::String& text)
{
    wanted = text.trim();
    found.clear();
    ++searchNumber;
    liveSearch->store (searchNumber);
    searching = false;
    if (wanted.length() >= 2) startSearch();
    rebuild();
}

void BrowserPanel::startSearch()
{
    searching = true;
    pool.addJob ([this, text = wanted, where = searchedFolders(), cards = wildcards, number = searchNumber, live = liveSearch, weak = juce::WeakReference<BrowserPanel> (this)]
    {
        juce::Thread::sleep (150);                          // the user may still be typing
        std::vector<Row> hits;
        std::vector<juce::File> waiting (where.rbegin(), where.rend());
        const auto report = [&] (bool finished)
        {
            juce::MessageManager::callAsync ([weak, number, finished, hits]
            {
                if (weak == nullptr || weak->searchNumber != number) return;
                weak->found = hits;
                weak->searching = ! finished;
                weak->rebuild();
            });
        };
        auto last = juce::Time::getMillisecondCounter();
        while (! waiting.empty() && hits.size() < kMostFound)
        {
            const auto folder = waiting.back();
            waiting.pop_back();
            for (const auto& entry : juce::RangedDirectoryIterator (folder, false, "*", juce::File::findFilesAndDirectories | juce::File::ignoreHiddenFiles))
            {
                if (live->load() != number) return;
                const auto f = entry.getFile();
                const auto name = f.getFileName();
                if (entry.isDirectory()) { if (! f.isSymbolicLink() && ! name.startsWithChar ('.') && ! name.startsWithChar ('$') && name != "node_modules") waiting.push_back (f); continue; }
                if (! name.containsIgnoreCase (text) || ! matches (name, cards)) continue;
                hits.push_back ({ f.hasFileExtension (kProjects) ? Kind::project : Kind::sound, name, f.getFullPathName(), 0, false, false, f.getFullPathName() });
                if (hits.size() >= kMostFound) break;
            }
            if (juce::Time::getMillisecondCounter() - last > 300) { last = juce::Time::getMillisecondCounter(); report (false); }
        }
        report (true);
    });
}

void BrowserPanel::addFolder (const juce::File& f)
{
    own.addIfNotAlreadyThere (f.getFullPathName());
    session.settings->setValue ("browserFolders", own.joinIntoString ("\n"));
    open.insert (f.getFullPathName());
    if (tab != Tab::all && tab != Tab::sounds) showTab (Tab::sounds);
    rebuild();
}

void BrowserPanel::showFolder (const juce::File& f, bool show)
{
    if (show) open.insert (f.getFullPathName()); else open.erase (f.getFullPathName());
    rebuild();
}

void BrowserPanel::star (const juce::String& path)
{
    if (starred.contains (path)) starred.removeString (path); else starred.add (path);
    session.settings->setValue ("browserStarred", starred.joinIntoString ("\n"));
    rebuild();
}

// ---- What can be done with it ----------------------------------------------

void BrowserPanel::toggle (const Row& r)
{
    const auto key = r.key;
    if (open.contains (key)) open.erase (key); else open.insert (key);
    rebuild();
}

void BrowserPanel::hear (const Row& r)
{
    shownSample = nullptr;
    heardAt = juce::Time::getMillisecondCounter();
    if (! hearButton.getToggleState()) return;
    session.preview (r.path.toStdString(), [weak = juce::WeakReference<BrowserPanel> (this), path = r.path] (const SamplePtr& s)
    {
        if (weak == nullptr) return;
        weak->shownSample = s;
        if (s == nullptr) weak->session.setStatus ("cannot read " + juce::File::createFileWithoutCheckingPath (path).getFileName());
        weak->repaint (weak->infoArea);
    });
}

void BrowserPanel::describe (const Row& r)
{
    info.clear();
    info.add (r.name);
    if (r.kind == Kind::plugin) { info.add ("Maker|" + r.plugin->manufacturerName); info.add ("Kind|" + juce::String (r.plugin->isInstrument ? "Instrument" : "Effect") + " " + r.plugin->version); }
    if (juce::File::isAbsolutePath (r.path) && r.kind != Kind::folder)
    {
        const juce::File f (r.path);
        if (r.kind == Kind::sound) if (const auto i = session.samples.info (f)) info.add ("Audio|" + juce::String (i->seconds, 2) + "s " + juce::String (i->sampleRate / 1000.0, 1) + "kHz " + (i->channels == 1 ? "mono" : i->channels == 2 ? "stereo" : juce::String (i->channels) + "ch"));
        info.add ("Date|" + f.getLastModificationTime().formatted ("%d %b %Y %H:%M"));
        info.add ("Size|" + juce::File::descriptionOfSizeInBytes (f.getSize()));
    }
    if (r.path.startsWith ("builtin:")) info.add ("Audio|made by Son");
    else if (r.path.isNotEmpty()) info.add ("Path|" + r.path);
    repaint (infoArea);
}

void BrowserPanel::use (int index)
{
    const auto* found_ = row (index);
    if (found_ == nullptr) return;
    const auto r = *found_;                                 // the rows change on the way
    switch (r.kind)
    {
        case Kind::sound: session.stopPreview(); session.addSampler (r.path.toStdString()); break;
        case Kind::project: if (onOpenProject) onOpenProject (juce::File (r.path)); break;
        case Kind::plugin: usePlugin (session, *r.plugin); break;
        case Kind::pattern: session.selectPattern (r.id); break;
        case Kind::channel: session.selectChannel (r.id); if (onOpenChannel) onOpenChannel(); break;
        case Kind::group: case Kind::folder: case Kind::note: break;            // a click opens them
    }
}

void BrowserPanel::listBoxItemClicked (int index, const juce::MouseEvent& e)
{
    const auto* r = row (index);
    if (r == nullptr) return;
    if (e.mods.isPopupMenu()) { showMenu (*r); return; }
    if (r->expandable) { if (e.getNumberOfClicks() == 1) toggle (Row (*r)); return; }
    if (r->kind == Kind::sound && e.getNumberOfClicks() == 1 && juce::Time::getMillisecondCounter() - heardAt > 200) hear (*r);
}

void BrowserPanel::returnKeyPressed (int index) { if (const auto* r = row (index)) { if (r->expandable) toggle (Row (*r)); else use (index); } }

void BrowserPanel::selectedRowsChanged (int index)
{
    const auto* r = row (index);
    if (r == nullptr) return;
    shownSample = nullptr;
    describe (*r);
    if (r->kind == Kind::sound) hear (*r);
}

juce::var BrowserPanel::getDragSourceDescription (const juce::SparseSet<int>& chosen)
{
    const auto* r = chosen.isEmpty() ? nullptr : row (chosen[0]);
    if (r == nullptr) return {};
    if (r->kind == Kind::sound) return Dragged { Dragged::Kind::sound, r->path }.description();
    if (r->kind == Kind::pattern) return Dragged { Dragged::Kind::pattern, juce::String (r->id) }.description();
    if (r->kind == Kind::plugin) return Dragged { Dragged::Kind::plugin, r->plugin->createIdentifierString() }.description();
    return {};
}

juce::String BrowserPanel::getNameForRow (int i) { const auto* r = row (i); return r != nullptr ? r->name : juce::String(); }

void BrowserPanel::showMenu (const Row& r)
{
    juce::PopupMenu m;
    const auto weak = juce::WeakReference<BrowserPanel> (this);
    const auto run = [weak, r] (auto action) { return [weak, r, action] { if (weak != nullptr) action (*weak, r); }; };
    const juce::File file = juce::File::isAbsolutePath (r.path) ? juce::File (r.path) : juce::File();
    if (r.kind == Kind::pattern) m = patternMenu (session, r.id);
    if (r.kind == Kind::sound)
    {
        m.addItem ("Add to the channel rack", run ([] (BrowserPanel& b, const Row& x) { b.session.addSampler (x.path.toStdString()); }));
        const auto* c = session.project().findChannel (session.channel());
        m.addItem (c != nullptr ? "Load into " + utf8 (c->name) : "Load into the channel", c != nullptr && c->type == ChannelType::sampler, false,
                   run ([] (BrowserPanel& b, const Row& x) { b.session.loadSample (b.session.channel(), x.path.toStdString()); }));
        m.addItem ("Add to the playlist", file != juce::File(), false, run ([file] (BrowserPanel& b, const Row&)
        {
            std::set<Id> made;
            const auto at = b.session.songMode() ? floorTo (static_cast<Tick> (b.session.engine.positionTicks()), b.session.project().timeSignature.barTicks()) : 0;
            if (const auto result = b.session.importAudio ({ file }, 0, at, made); result.failed() && b.onProblem) b.onProblem (result);
        }));
    }
    if (r.kind == Kind::project) m.addItem ("Open", run ([] (BrowserPanel& b, const Row& x) { if (b.onOpenProject) b.onOpenProject (juce::File (x.path)); }));
    if (r.kind == Kind::plugin)
    {
        m.addItem (r.plugin->isInstrument ? "Add to the channel rack" : "Add to the selected mixer track", run ([] (BrowserPanel& b, const Row& x) { usePlugin (b.session, *x.plugin); }));
        m.addItem ("Manage plugins...", run ([] (BrowserPanel& b, const Row&) { if (b.onFindPlugins) b.onFindPlugins(); }));
    }
    if (r.kind == Kind::channel) m.addItem ("Open", run ([] (BrowserPanel& b, const Row& x) { b.session.selectChannel (x.id); if (b.onOpenChannel) b.onOpenChannel(); }));
    if (r.kind == Kind::sound || r.kind == Kind::folder)
    {
        if (m.getNumItems() > 0) m.addSeparator();
        m.addItem (starred.contains (r.path) ? "Remove star" : "Star", run ([] (BrowserPanel& b, const Row& x) { b.star (x.path); }));
    }
    if (r.kind == Kind::folder && own.contains (r.path))
        m.addItem ("Remove from the browser", run ([] (BrowserPanel& b, const Row& x) { b.own.removeString (x.path); b.session.settings->setValue ("browserFolders", b.own.joinIntoString ("\n")); b.rebuild(); }));
    else if (r.kind == Kind::folder) m.addItem ("Keep in the list of folders", run ([] (BrowserPanel& b, const Row& x) { b.addFolder (juce::File (x.path)); }));
    if (file != juce::File()) m.addItem ("Show in the system's file manager", [file] { file.revealToUser(); });
    if (m.getNumItems() > 0) m.showMenuAsync (juce::PopupMenu::Options().withMousePosition());
}

// ---- Looks ------------------------------------------------------------------

void BrowserPanel::timerCallback()
{
    const float now = session.previewProgress();
    if (now != shownProgress) { shownProgress = now; repaint (infoArea); }
}

void BrowserPanel::resized()
{
    auto r = getLocalBounds().withTrimmedRight (1);
    auto header = r.removeFromTop (kHeader).reduced (4, 2);
    for (auto* b : { &closeButton, &refreshButton, &addButton, &hearButton }) b->setBounds (header.removeFromRight (24));
    auto line = r.removeFromTop (kTabs).reduced (4, 0);
    int letters = 0;
    for (auto* n : kTabNames) letters += juce::String (n).length() + 2;
    int used = 0;
    for (std::size_t i = 0; i < tabs.size(); ++i)
    {
        const int from = line.getX() + used * line.getWidth() / letters;
        used += juce::String (kTabNames[i]).length() + 2;
        tabs[i] = { from, line.getY(), line.getX() + used * line.getWidth() / letters - from, line.getHeight() };
    }
    searchBox.setBounds (r.removeFromBottom (kSearch).reduced (4, 2).withTrimmedLeft (22));
    infoArea = r.removeFromBottom (std::min (kInfo, r.getHeight() / 3));
    list.setBounds (r.reduced (0, 3));
}

void BrowserPanel::mouseDown (const juce::MouseEvent& e)
{
    for (std::size_t i = 0; i < tabs.size(); ++i) if (tabs[i].contains (e.getPosition())) { searchBox.setText ({}, false); wanted = {}; showTab (static_cast<Tab> (i)); return; }
    if (infoArea.contains (e.getPosition())) if (const auto* r = row (list.getSelectedRow()); r != nullptr && r->kind == Kind::sound) { if (shownProgress >= 0) session.stopPreview(); else hear (*r); }
}

void BrowserPanel::paint (juce::Graphics& g)
{
    const auto& t = Theme::get();
    g.fillAll (t.panel);
    g.setColour (t.background);
    g.fillRect (0, 0, getWidth(), kHeader);
    g.setColour (t.line);
    g.fillRect (0, kHeader - 1, getWidth(), 1);
    drawIcon (g, Icon::browser, { 9, 6, 16, 16 }, t.accent);
    drawText (g, "Browser", { 32, 0, getWidth() - 130, kHeader }, t.text);
    g.setFont (monoFont (6.6f));
    for (std::size_t i = 0; i < tabs.size(); ++i)
    {
        const bool on = static_cast<Tab> (i) == tab && wanted.isEmpty();
        const auto r = tabs[i].reduced (1, 3);
        if (on) { drawGlow (g, r, t.accent, 0.3f, 2); g.setColour (t.accent); g.fillRect (r); drawBold (g, kTabNames[i], r, t.background, juce::Justification::centred, 6.6f); continue; }
        g.setColour (t.dim);
        g.setFont (monoFont (6.6f));
        g.drawText (kTabNames[i], r, juce::Justification::centred, false);
    }
    drawIcon (g, Icon::search, { 7, searchBox.getY() + 4, 16, 16 }, t.dim);

    g.setColour (t.line);
    g.fillRect (0, infoArea.getY(), getWidth(), 1);
    g.fillRect (getWidth() - 1, 0, 1, getHeight());
    auto r = infoArea.reduced (8, 6);
    if (shownSample != nullptr && ! shownSample->peaks.empty())
    {
        const auto wave = r.removeFromBottom (26);
        const auto& peaks = shownSample->peaks;
        const int width = wave.getWidth();
        std::vector<Column> columns;
        const float middle = static_cast<float> (wave.getCentreY());
        for (int x = 0; x < width; ++x)
        {
            const auto from = static_cast<std::size_t> (x) * peaks.size() / static_cast<std::size_t> (width), to = std::max (from + 1, static_cast<std::size_t> (x + 1) * peaks.size() / static_cast<std::size_t> (width));
            float low = 0, high = 0;
            for (auto k = from; k < std::min (to, peaks.size()); ++k) { high = std::max (high, peaks[k].high); low = std::min (low, peaks[k].low); }
            columns.push_back ({ middle - std::min (1.0f, high) * 12.0f, middle - std::max (-1.0f, low) * 12.0f });
        }
        drawWave (g, wave.getX(), middle, columns, {});
        if (shownProgress >= 0 && shownProgress < 1)
        {
            const int x = wave.getX() + juce::roundToInt (shownProgress * static_cast<float> (width));
            g.setColour (t.panel.withAlpha (0.6f));
            g.fillRect (wave.withLeft (x));
            g.setColour (t.text);
            g.fillRect (x, wave.getY(), 1, wave.getHeight());
        }
    }
    g.setFont (monoFont (6.8f));
    g.setColour (t.dim);
    for (int i = 0; i < info.size() && r.getHeight() >= 13; ++i)
    {
        const auto line = r.removeFromTop (14);
        const auto value = info[i].fromFirstOccurrenceOf ("|", false, false);
        g.setColour (i == 0 ? t.text : t.dim);
        if (i == 0) { g.drawText (info[i], line, juce::Justification::centredLeft, true); continue; }
        g.drawText (info[i].upToFirstOccurrenceOf ("|", false, false), line, juce::Justification::centredLeft, false);
        const int room = (line.getWidth() - 44) / 7;               // paths lose their beginning, not the end
        g.setColour (t.text.withAlpha (0.8f));
        g.drawText (value.length() > room ? ".." + value.getLastCharacters (std::max (0, room - 2)) : value, line.withTrimmedLeft (42), juce::Justification::centredLeft, false);
    }
    if (info.isEmpty()) g.drawText ("Click a sound to hear it,", infoArea.reduced (8, 6).removeFromTop (14), juce::Justification::centredLeft, true);
    if (info.isEmpty()) g.drawText ("then drag it to a window.", infoArea.reduced (8, 6).withTrimmedTop (14).removeFromTop (14), juce::Justification::centredLeft, true);
}

void BrowserPanel::paintListBoxItem (int index, juce::Graphics& g, int w, int h, bool selected)
{
    const auto* r = row (index);
    if (r == nullptr) return;
    const auto& t = Theme::get();
    if (selected) { g.setColour (t.raised.interpolatedWith (t.accent, 0.1f)); g.fillRect (0, 0, w, h); g.setColour (t.accent); g.fillRect (0, 0, 2, h); }
    int x = 6 + r->depth * 13;
    if (r->expandable) drawIcon (g, r->open ? Icon::down : Icon::right, { x, h / 2 - 4, 8, 8 }, t.dim);
    x += 12;
    if (r->kind == Kind::note) { drawText (g, r->name, { x, 0, w - x, h }, t.dim); return; }
    auto colour = r->kind == Kind::folder ? t.second : r->kind == Kind::group ? t.accent : r->kind == Kind::plugin ? t.clips[1] : t.accent;
    const auto& p = session.project();
    if (r->kind == Kind::pattern) if (const auto* x_ = p.findPattern (r->id)) colour = t.clip (x_->colour);
    if (r->kind == Kind::channel) if (const auto* x_ = p.findChannel (r->id)) colour = t.clip (x_->colour);
    drawIcon (g, iconOf (r->kind), { x, h / 2 - 7, 14, 14 }, colour);
    const bool current = (r->kind == Kind::pattern && r->id == session.pattern()) || (r->kind == Kind::channel && r->id == session.channel());
    drawText (g, r->name, { x + 20, 0, w - x - 24, h }, selected || current || r->kind == Kind::group ? t.text : t.text.withAlpha (0.78f));
    if (r->path.isNotEmpty() && starred.contains (r->path)) drawIcon (g, Icon::star, { w - 16, h / 2 - 5, 10, 10 }, t.warn.interpolatedWith (t.accent, 0.5f));
}
} // namespace son
