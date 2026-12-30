#include "Session.h"
#include "../Mixer/MixerOps.h"
#include "../Playlist/ClipOps.h"
#include "../Plugins/PluginPresets.h"
#include "../Project/ProjectFile.h"

namespace son
{
PluginCatalog::Options Session::catalogOptions (const Options& o)
{
    juce::VST3PluginFormat format;
    const auto here = juce::File::getSpecialLocation (juce::File::currentExecutableFile);
    return { o.settingsFile.getSiblingFile ("plugins.xml"),
             o.pluginScanner != juce::File() ? o.pluginScanner : here.getSiblingFile (juce::String ("SonPluginScan") + here.getFileExtension()),
             o.pluginFolders ? *o.pluginFolders : format.getDefaultLocationsToSearch(), o.pluginTimeoutMs };
}

Session::Session (const Options& options) : presetsFolder (options.settingsFile.getSiblingFile ("Synth presets")), effectPresetsFolder (options.settingsFile.getSiblingFile ("Effect presets")), sessionsFolder (options.settingsFile.getSiblingFile ("Sessions")), recovery (options.settingsFile.getSiblingFile ("Recovery")), catalog (catalogOptions (options)), pluginPresetsFolder (options.settingsFile.getSiblingFile ("Plugin presets")), recoveryIntervalMs (options.recoveryIntervalMs), useDevices (options.openDevices),
      recordingsFolder (options.recordings != juce::File() ? options.recordings : juce::File::getSpecialLocation (juce::File::userMusicDirectory).getChildFile ("Son Recordings"))
{
    juce::PropertiesFile::Options o;
    o.applicationName = "Son";
    o.millisecondsBeforeSaving = 1000;
    settings = std::make_unique<juce::PropertiesFile> (options.settingsFile, o);
    recentFiles.setMaxNumberOfItems (10);
    recentFiles.restoreFromString (settings->getValue ("recent"));
    recentFiles.removeNonExistentFiles();

    store.onChange = [this] { validateSelection(); rebuildPlan(); listeners.call (&Listener::projectChanged); };
    samples.onLoaded = [this] { rebuildPlan(); listeners.call (&Listener::projectChanged); };
    builder.setStretch ([this] (const SamplePtr& sample, double stretch, double semitones) { return stretcher.get ({ sample, stretch, semitones }); });
    stretcher.onReady = [this] { rebuildPlan(); listeners.call (&Listener::projectChanged); };
    builder.setPlugins ([this] (Id owner) { return plugins.instance (owner); });
    engine.setCaptureSink (&recorder);
    validateSelection();
    rebuildPlan();

    if (useDevices)
    {
        const auto saved = settings->getXmlValue ("audioDevice");
        if (saved != nullptr) saved->setAttribute ("audioInputDeviceName", "");      // opened when a track is armed, so the microphone is not in use before
        const auto error = devices.initialise (0, 2, saved.get(), true);
        if (saved == nullptr)
            for (auto& input : juce::MidiInput::getAvailableDevices()) devices.setMidiInputDeviceEnabled (input.identifier, true);
        devices.addAudioCallback (this);
        devices.addMidiInputDeviceCallback ({}, this);
        devices.addChangeListener (this);
        setStatus (error.isEmpty() ? "ready" : "audio device problem: " + error);
    }
    if (catalog.culprit().isNotEmpty()) setStatus (catalog.culprit() + " is blocked: Son stopped while loading it last time. See Options > Plugins.");
    startTimerHz (30);
}

Session::~Session()
{
    stopTimer();
    cancelExport();
    if (exportJob.valid()) exportJob.wait();
    recovery.clear();                               // leaving on purpose: what is not saved was discarded
    if (useDevices)
    {
        devices.removeChangeListener (this);
        devices.removeMidiInputDeviceCallback ({}, this);
        devices.removeAudioCallback (this);
        devices.closeAudioDevice();
    }
}

// ---- selection ------------------------------------------------------------

void Session::validateSelection()
{
    const auto& p = store.get();
    if (p.findPattern (selectedPattern) == nullptr) selectedPattern = p.patterns.empty() ? 0 : p.patterns.front()->id;
    if (p.findChannel (selectedChannel) == nullptr) selectedChannel = p.channels.empty() ? 0 : p.channels.front()->id;
    if (p.findMixerTrack (selectedMixerTrack) == nullptr) selectedMixerTrack = kMasterId;
    liveChannel = selectedChannel;
}

void Session::selectPattern (Id id)
{
    const bool putDown = picked.has_value();
    picked.reset();
    if (id == selectedPattern)
    {
        if (putDown) listeners.call (&Listener::selectionChanged);
        return;
    }
    commitRecording();                              // finished notes belong to the pattern they were played over
    selectedPattern = id;
    validateSelection();
    rebuildPlan();
    listeners.call (&Listener::selectionChanged);
}

void Session::pickClip (const Clip& clip)
{
    if (! clip.isAudio()) return;
    picked = clip;
    listeners.call (&Listener::selectionChanged);
}

void Session::selectChannel (Id id)
{
    if (id == selectedChannel) return;
    selectedChannel = id;
    validateSelection();
    listeners.call (&Listener::selectionChanged);
}

void Session::selectMixerTrack (Id id)
{
    if (id == selectedMixerTrack) return;
    selectedMixerTrack = id;
    validateSelection();
    listeners.call (&Listener::selectionChanged);
}

void Session::rebuildPlan()
{
    builder.setSampleRate (builtRate = deviceRate);
    plugins.sync (store.get(), builtRate);
    const auto lookup = [this] (const std::string& s) { return samples.get (s); };
    auto stretches = stretchesOf (store.get());
    if (exportProject) stretches.merge (stretchesOf (*exportProject));
    stretcher.want (stretches);
    std::map<Id, InputPair> monitors;
    for (auto& [id, input] : trackInputs)
        if (const auto* t = store.get().findTrack (id); t != nullptr && input.monitor && ! t->mute) monitors[id] = input.inputs;
    builder.setMonitors (std::move (monitors));
    auto plan = playSong ? builder.buildSong (store.get(), lookup) : builder.build (store.get(), selectedPattern, lookup);
    mixLatency = plan->mixer.latency;
    engine.publish (std::move (plan));
}

std::set<Stretcher::Key> Session::stretchesOf (const Project& p)
{
    std::set<Stretcher::Key> keys;
    for (auto& c : *p.clips)
        if (c.isAudio() && (c.audio.stretch != 1.0 || c.audio.semitones != 0.0))
            if (const auto file = samples.get (c.audio.source)) keys.insert ({ file, c.audio.stretch, c.audio.semitones });
    for (auto& c : p.channels)
        if (c->type == ChannelType::sampler && c->sampler.stretches())
            if (const auto file = samples.get (c->sampler.source)) keys.insert ({ file, c->sampler.time, 0.0 });
    return keys;
}

ClipAudio Session::clipAudio (const AudioRegion& a)
{
    return audioOf (a, [this] (const std::string& s) { return samples.get (s); },
                    [this] (const SamplePtr& sample, double stretch, double semitones) { return stretcher.get ({ sample, stretch, semitones }); });
}

juce::String Session::stretchProgress (const AudioRegion& a)
{
    const auto file = samples.get (a.source);
    if (file == nullptr || (a.stretch == 1.0 && a.semitones == 0.0)) return {};
    const Stretcher::Key key { file, a.stretch, a.semitones };
    switch (stretcher.status (key))
    {
        case Stretcher::Status::ready:  return {};
        case Stretcher::Status::failed: return "too long to stretch";
        case Stretcher::Status::working: break;
    }
    return "stretching " + juce::String (juce::roundToInt (stretcher.progress (key) * 100.0f)) + "%";
}

Tick Session::currentPatternLength() const
{
    const auto* p = project().findPattern (selectedPattern);
    return p != nullptr ? patternLength (*p, project().timeSignature) : project().timeSignature.barTicks();
}

// ---- transport ------------------------------------------------------------

void Session::send (const EngineCommand& c)
{
    const std::scoped_lock lock (commandMutex);
    engine.send (c);
}

void Session::setSongMode (bool on)
{
    if (on == playSong) return;
    if (engine.recording && isPlaying()) { setStatus ("stop recording before switching between song and pattern"); return; }
    const bool wasPlaying = isPlaying();
    commitRecording();
    stop();                                          // the two modes count from different places
    playSong = on;
    rebuildPlan();
    if (wasPlaying) send ({ EngineCommand::Type::play });
    listeners.call (&Listener::selectionChanged);
    setStatus (on ? "song mode: playing the playlist" : "pattern mode: looping the selected pattern");
}

std::optional<TargetInfo> Session::findTarget (const AutomationTarget& t) const { return son::findTarget (project(), t, [this] (Id id) { return plugins.instance (id); }); }
std::vector<AutomationTarget> Session::targetsOf (Id owner) const { return son::targetsOf (project(), owner, [this] (Id id) { return plugins.instance (id); }); }

std::optional<float> Session::automatedPosition (const AutomationTarget& t) const
{
    const auto lane = builder.automation().find (t);
    if (! playSong || lane == builder.automation().end()) return {};
    return laneValue (lane->second, engine.positionTicks());
}

Id Session::automationClip (const AutomationTarget& t) const
{
    const double now = playSong ? engine.positionTicks() : 0.0;
    const Clip* found = nullptr;
    for (auto& c : *project().clips)
    {
        if (! c.isAutomation() || c.automation->target != t) continue;
        if (static_cast<double> (c.start) <= now && now < static_cast<double> (c.end())) return c.id;
        if (found == nullptr || c.start < found->start) found = &c;
    }
    return found != nullptr ? found->id : 0;
}

void Session::automate (const AutomationTarget& t)
{
    const auto info = findTarget (t);
    auto clip = automationClip (t);
    if (clip == 0 && info)
    {
        const auto name = info->owner + " " + info->label;
        store.edit ("Automate " + name, [&] (Project& p) { clip = addAutomationClip (p, t, name, ParamScale (info->range).position (info->value)); });
        setStatus (juce::String::fromUTF8 (name.c_str()) + " can now be drawn in the playlist" + (playSong ? "" : "; press L or [SONG] to hear it"));
    }
    if (clip != 0 && showAutomation) showAutomation (clip);
}

std::optional<Tick> Session::songToPattern (Tick at) const
{
    for (auto& c : *project().clips)
        if (! c.isAudio() && c.pattern == selectedPattern && at >= c.start && at < c.end()) return (at - c.start + c.offset) % currentPatternLength();
    return {};
}

double Session::patternPosition() const
{
    const double at = engine.positionTicks();
    if (! playSong) return at;
    const auto local = songToPattern (static_cast<Tick> (at));
    return local ? static_cast<double> (*local) : -1.0;
}

void Session::seekInPattern (Tick t)
{
    if (! playSong) { seek (t); return; }
    // Prefer the clip under the playhead, then the first one that reaches this point.
    const auto now = static_cast<Tick> (engine.positionTicks());
    std::optional<Tick> target;
    for (auto& c : *project().clips)
    {
        if (c.isAudio() || c.pattern != selectedPattern) continue;
        const Tick length = currentPatternLength(), at = c.start + ((t - c.offset) % length + length) % length;
        if (at >= c.end()) continue;
        if (now >= c.start && now < c.end()) { target = at; break; }
        if (! target || at < *target) target = at;
    }
    if (target) seek (*target);
}

void Session::togglePlay()
{
    send ({ isPlaying() ? EngineCommand::Type::pause : EngineCommand::Type::play });
}

void Session::stop()
{
    send ({ EngineCommand::Type::stop });
    engine.recording = false;
    finishAudioRecording();
}

void Session::toggleRecord()
{
    if (engine.recording)
    {
        engine.recording = false;
        setStatus ("recording off");
        finishAudioRecording();
        return;
    }
    const bool audio = std::any_of (trackInputs.begin(), trackInputs.end(), [this] (auto& t) { return t.second.armed && project().findTrack (t.first) != nullptr; });
    if (audio)
    {
        setSongMode (true);                         // audio is recorded into the playlist
        if (! startAudioRecording()) return;
    }
    engine.recording = true;
    if (! isPlaying()) send ({ EngineCommand::Type::play });
    setStatus (audio ? "recording audio into the armed tracks" : "recording notes into the selected channel");
}

// ---- audio recording ------------------------------------------------------

juce::Result Session::openInputs()
{
    if (! useDevices) return juce::Result::ok();
    if (auto* d = devices.getCurrentAudioDevice(); d != nullptr && ! d->getActiveInputChannels().isZero()) return juce::Result::ok();
    auto* type = devices.getCurrentDeviceTypeObject();
    if (type == nullptr) return juce::Result::fail ("There is no audio device. Choose one in Options > Audio and MIDI.");
    const auto previous = devices.getAudioDeviceSetup();
    auto setup = previous;
    if (setup.inputDeviceName.isEmpty())
    {
        const auto names = type->getDeviceNames (true);
        const auto wanted = settings->getValue ("audioInput");
        setup.inputDeviceName = ! type->hasSeparateInputsAndOutputs() ? setup.outputDeviceName
                                : names.contains (wanted) ? wanted : names[std::max (0, type->getDefaultDeviceIndex (true))];
    }
    if (setup.inputDeviceName.isEmpty()) return juce::Result::fail ("No microphone or other audio input was found. Connect one, or choose it in Options > Audio and MIDI.");
    setup.useDefaultInputChannels = false;
    setup.inputChannels.parseString (settings->getValue ("audioInputChannels", "11"), 2);
    if (setup.inputChannels.isZero()) setup.inputChannels.setRange (0, 2, true);
    auto error = devices.setAudioDeviceSetup (setup, true);
    if (auto* d = devices.getCurrentAudioDevice(); error.isEmpty() && (d == nullptr || d->getActiveInputChannels().isZero())) error = "it has no usable channels";
    if (error.isEmpty()) return juce::Result::ok();
    devices.setAudioDeviceSetup (previous, true);
    return juce::Result::fail ("The audio input \"" + setup.inputDeviceName + "\" could not be opened: " + error
                               + "\n\nCheck that it is connected and that your system's privacy settings let desktop apps use the microphone. You can choose another input in Options > Audio and MIDI.");
}

juce::Result Session::setTrackInput (Id track, TrackInput input)
{
    if (recorder.active()) return juce::Result::fail ("Stop recording before changing inputs.");
    if (input.armed || input.monitor)
        if (const auto r = openInputs(); r.failed()) return r;
    trackInputs[track] = input;
    rebuildPlan();
    listeners.call (&Listener::projectChanged);
    return juce::Result::ok();
}

juce::StringArray Session::inputNames() const
{
    if (! useDevices) return { "Input 1", "Input 2" };
    juce::StringArray names;
    if (auto* d = devices.getCurrentAudioDevice())
    {
        const auto all = d->getInputChannelNames();
        const auto active = d->getActiveInputChannels();
        for (int i = 0; i < all.size(); ++i) if (active[i]) names.add (all[i]);
    }
    return names;
}

float Session::inputLevel (InputPair p) const
{
    float level = 0;
    for (int c : { p.left, p.right }) if (c >= 0 && c < Engine::maxMeteredInputs) level = std::max (level, inputLevels[static_cast<std::size_t> (c)]);
    return level;
}

bool Session::startAudioRecording()
{
    if (const auto r = openInputs(); r.failed()) { setStatus (r.getErrorMessage().upToFirstOccurrenceOf ("\n", false, false)); return false; }
    const auto folder = currentFile != juce::File() ? currentFile.getParentDirectory().getChildFile ("Audio") : recordingsFolder;
    std::vector<AudioRecorder::Source> sources;
    juce::StringArray taken;
    for (auto& t : project().tracks)
    {
        const auto input = trackInput (t.id);
        if (! input.armed) continue;
        const auto name = juce::File::createLegalFileName (juce::String::fromUTF8 (t.name.c_str())).trim() + juce::Time::getCurrentTime().formatted (" %Y-%m-%d %H-%M-%S");
        auto file = folder.getNonexistentChildFile (name, ".wav");
        for (int n = 2; taken.contains (file.getFullPathName(), true); ++n) file = folder.getNonexistentChildFile (name + " " + juce::String (n), ".wav");
        taken.add (file.getFullPathName());
        sources.push_back ({ t.id, input.inputs, file });
    }
    if (const auto r = recorder.start (std::move (sources), deviceRate); r.failed()) { setStatus (r.getErrorMessage()); return false; }
    recordingLag = recordingOffsetMs() / 1000.0 + mixLatency / deviceRate;
    if (auto* d = devices.getCurrentAudioDevice()) recordingLag += (d->getInputLatencyInSamples() + d->getOutputLatencyInSamples()) / deviceRate;
    engine.capturing = true;
    return true;
}

void Session::finishAudioRecording()
{
    if (! recorder.active()) return;
    const auto r = recorder.finish();
    const double total = static_cast<double> (r.frames) / r.rate;
    auto next = project();
    if (! placeRecording (next, r, recordingLag))
    {
        for (auto& t : r.takes) t.file.deleteFile();                        // nothing was recorded into them
        engine.capturing = false;
        setStatus (r.error.isNotEmpty() ? r.error : juce::String ("nothing was recorded"));
        return;
    }
    store.edit ("Record audio", [&] (Project& p) { p = std::move (next); });
    engine.capturing = false;                                               // the song now reaches the end of what was recorded
    float peak = 0;
    for (auto& t : r.takes) peak = std::max (peak, t.peak);
    auto text = "recorded " + juce::String (total, 1) + " s, peak " + juce::String (juce::Decibels::gainToDecibels (peak), 1) + " dB";
    if (peak >= 1.0f) text += " (too loud, clipped)";
    if (peak < 1.0e-4f) text += "; the input was silent";
    if (r.lost > 0) text += "; the disk was too slow, " + juce::String (static_cast<double> (r.lost) / r.rate, 2) + " s are missing";
    if (r.error.isNotEmpty()) text = r.error;
    setStatus (text);
}

void Session::pollRecording()
{
    for (int c = 0; c < Engine::maxMeteredInputs; ++c)
        inputLevels[static_cast<std::size_t> (c)] = std::max (engine.takeInputPeak (c), inputLevels[static_cast<std::size_t> (c)] * 0.8f);
    if (! recorder.active()) return;
    recorder.poll();
    const auto end = [this] (const juce::String& why) { stop(); setStatus (why + "; " + statusText); };
    if (recorder.failed()) end ("recording stopped");
    else if (recorder.seconds() > AudioRecorder::maxSeconds) end ("recording stopped at its longest length");
    else if (deviceRate != recorder.sampleRate() || (useDevices && devices.getCurrentAudioDevice() == nullptr)) end ("recording stopped because the audio device changed");
}

juce::Result Session::importAudio (const juce::Array<juce::File>& files, Id track, Tick at, std::set<Id>& made)
{
    struct Item { juce::File file; SampleLibrary::Info info; };
    std::vector<Item> items;
    juce::StringArray refused;
    for (auto& f : files)
    {
        const auto info = samples.info (f);
        if (! info) refused.add (f.getFileName() + " is not an audio file that Son can read.");
        else if (info->seconds > SampleLibrary::maxSeconds) refused.add (f.getFileName() + " is longer than " + juce::String (juce::roundToInt (SampleLibrary::maxSeconds / 60.0)) + " minutes.");
        else items.push_back ({ f, *info });
    }
    samples.forgetMissing();
    for (auto& item : items) samples.get (item.file.getFullPathName().toStdString());      // starts loading
    if (! items.empty()) store.edit (items.size() > 1 ? "Import audio files" : "Import audio", [&] (Project& p)
    {
        std::size_t row = 0;
        if (track != 0) while (row < p.tracks.size() && p.tracks[row].id != track) ++row;
        for (auto& item : items)
        {
            const Tick end = at + audioTicks (item.info.seconds, p.bpm);
            if (track == 0)
                while (row < p.tracks.size() && std::any_of (p.clips->begin(), p.clips->end(), [&] (auto& c) { return c.track == p.tracks[row].id && c.start < end && c.end() > at; })) ++row;
            if (row >= p.tracks.size()) { addTrack (p); row = p.tracks.size() - 1; }
            AudioRegion a;
            a.source = item.file.getFullPathName().toStdString();
            a.name = item.file.getFileNameWithoutExtension().toStdString();
            a.colour = p.tracks[row].colour;
            a.fileSeconds = a.seconds = item.info.seconds;
            made.insert (addAudioClip (p, p.tracks[row].id, at, std::move (a)));
            ++row;
        }
    });
    if (! made.empty()) setStatus (juce::String (static_cast<int> (made.size())) + (made.size() == 1 ? " file" : " files") + " added to the playlist" + (playSong ? "" : "; press L or [SONG] to hear it"));
    return refused.isEmpty() ? juce::Result::ok() : juce::Result::fail (refused.joinIntoString ("\n"));
}

// ---- sounds ---------------------------------------------------------------

void Session::preview (const std::string& source, std::function<void (SamplePtr)> shown)
{
    previewLoader.removeAllJobs (false, 0);         // those that have not started
    previewLoader.addJob ([this, source, shown = std::move (shown), number = ++previewCount, weak = juce::WeakReference<Session> (this)]
    {
        auto sample = samples.load (source, previewSeconds);
        juce::MessageManager::callAsync ([weak, sample = std::move (sample), shown, number, source]
        {
            if (weak == nullptr || weak->previewCount != number) return;
            weak->previewing = source;
            weak->previewer.play (sample);
            if (shown) shown (sample);
        });
    });
}

void Session::stopPreview()
{
    ++previewCount;
    previewer.stop();
}

juce::String Session::soundName (const std::string& source)
{
    const auto text = juce::String::fromUTF8 (source.c_str());
    if (text == "builtin:openhat") return "Open Hat";
    if (text.startsWith ("builtin:")) return text.substring (8, 9).toUpperCase() + text.substring (9);
    return juce::File::isAbsolutePath (text) ? juce::File (text).getFileNameWithoutExtension() : text;
}

bool Session::isSound (const juce::String& source) const
{
    return source.startsWith ("builtin:") || (juce::File::isAbsolutePath (source) && juce::WildcardFileFilter (samples.wildcard(), {}, {}).isFileSuitable (juce::File (source)));
}

Id Session::addSampler (const std::string& source)
{
    samples.forgetMissing();
    Id made = 0;
    store.edit ("Add " + soundName (source).toStdString(), [&] (Project& p) { made = addChannel (p, ChannelType::sampler, soundName (source).toStdString(), source); });
    selectChannel (made);
    return made;
}

void Session::loadSample (Id id, const std::string& source)
{
    const auto* now = project().findChannel (id);
    if (now == nullptr || now->type != ChannelType::sampler) return;
    samples.forgetMissing();
    store.edit ("Load sample", [&] (Project& p)
    {
        auto& c = *p.editChannel (id);
        if (c.name == "Sampler" || c.name == soundName (c.sampler.source).toStdString()) c.name = soundName (source).toStdString();
        c.sampler.source = source;
        c.sampler.start = c.sampler.loopStart = 0.0f;
        c.sampler.end = c.sampler.loopEnd = 1.0f;
    });
    selectChannel (id);
}

juce::Result Session::replaceAudioFile (const std::string& source, const juce::File& file)
{
    const auto info = samples.info (file);
    if (! info) return juce::Result::fail (file.getFileName() + " is not an audio file that Son can read.");
    samples.forgetMissing();
    const auto change = [&] (Clip& c)
    {
        if (c.audio.source != source) return;
        if (c.audio.reversed) c.audio.offset = std::max (0.0, c.audio.offset + info->seconds * c.audio.stretch - c.audio.fileSeconds);
        c.audio.source = file.getFullPathName().toStdString();
        c.audio.fileSeconds = info->seconds * c.audio.stretch;
    };
    store.edit ("Replace audio file", [&] (Project& p)
    {
        for (auto& c : p.clips.write()) change (c);
        moveSound (p, source, file.getFullPathName().toStdString());
    });
    if (picked) change (*picked);
    return juce::Result::ok();
}

void Session::seek (Tick t) { send ({ EngineCommand::Type::seek, 0, 0, 0, t }); }
void Session::bendWheel (float v) { bendPosition = v; send ({ EngineCommand::Type::wheels, liveChannel, 0, v, 0, modulationPosition }); }
void Session::modulationWheel (float v) { modulationPosition = v; send ({ EngineCommand::Type::wheels, liveChannel, 0, bendPosition, 0, v }); }
void Session::noteOn (int pitch, float velocity) { send ({ EngineCommand::Type::noteOn, liveChannel, pitch, velocity }); }
void Session::noteOff (int pitch) { send ({ EngineCommand::Type::noteOff, 0, pitch }); }

int Session::addTakenNotes (Project& p) const
{
    int outside = 0;
    for (auto n : take)
    {
        if (playSong)
        {
            const auto local = songToPattern (n.note.start);
            if (! local) { ++outside; continue; }
            n.note.start = *local;
        }
        if (p.findChannel (n.channel) != nullptr)
            if (auto* part = p.editPart (selectedPattern, n.channel))
            {
                convertStepsToNotes (*part, p.findPattern (selectedPattern)->stepCount);
                part->notes.push_back (n.note);
            }
    }
    return outside;
}

void Session::commitRecording()
{
    if (take.empty()) return;
    auto next = project();
    const int outside = addTakenNotes (next);
    take.clear();
    store.edit ("Record notes", [&] (Project& p) { p = std::move (next); });
    if (outside > 0) setStatus (juce::String (outside) + " notes not kept: the selected pattern was not playing there");
}

void Session::timerCallback()
{
    engine.collectGarbage();
    previewer.collect();
    if (deviceRate != builtRate) rebuildPlan();     // effects are built for one rate
    stretcher.poll();
    pollExport();
    pollPlugins();
    pollRecording();
    pollRecovery();
    RecordedNote n;
    while (engine.popRecorded (n)) take.push_back (n);
    // Notes become part of the pattern after each pass, so the next pass plays them back.
    if (const auto loop = engine.loopCount(); loop != lastLoop || ! isPlaying())
    {
        lastLoop = loop;
        commitRecording();
    }
    if (useDevices && devices.getCurrentAudioDevice() == nullptr)
    {
        if (++ticksWithoutDevice % 60 == 30)
        {
            const auto error = devices.initialiseWithDefaultDevices (0, 2);
            for (auto& [id, input] : trackInputs) if (error.isEmpty() && (input.armed || input.monitor) && openInputs().wasOk()) break;
            setStatus (error.isEmpty() && devices.getCurrentAudioDevice() != nullptr ? "switched to " + devices.getCurrentAudioDevice()->getName()
                                                                                     : juce::String ("no audio device; choose one in Options > Audio and MIDI"));
        }
    }
    else ticksWithoutDevice = 0;
}

// ---- plugins --------------------------------------------------------------

void Session::takePluginChanges (bool everything)
{
    for (auto& c : plugins.collect (everything))
    {
        if (c.byUser && ! everything)
            store.edit ("Change " + c.plugin, [&] (Project& p) { if (auto* s = pluginState (p, c.owner)) *s = c.after; });
        else                                         // not a step of its own: every state that had the old settings meant these
            store.amend ([&] (Project& p)
            {
                for (auto& [owner, ref] : pluginsOf (p))
                    if (owner == c.owner && ref->state == c.before) { *pluginState (p, owner) = c.after; break; }
            }, c.byUser);
    }
}

void Session::pollPlugins()
{
    if (catalog.poll())
    {
        plugins.retryFailed();
        rebuildPlan();
        listeners.call (&Listener::projectChanged);
    }
    const auto now = catalog.isScanning() ? catalog.progress() : juce::String();
    if (now != pluginProgress)
    {
        pluginProgress = now;
        setStatus (now.isNotEmpty() ? now : juce::String (catalog.plugins (true).size()) + " instruments and " + juce::String (catalog.plugins (false).size()) + " effects found");
    }
    if (! juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown()) takePluginChanges (false);
    if (plugins.latencyChanged()) rebuildPlan();
}

void Session::showPlugin (Id owner)
{
    if (const auto problem = plugins.problem (owner); problem.isNotEmpty()) setStatus (problem);
    else if (openPluginWindow) openPluginWindow (owner);
}

Id Session::addPluginChannel (const juce::PluginDescription& d)
{
    Id made = 0;
    store.edit ("Add " + d.name.toStdString(), [&] (Project& p)
    {
        made = addChannel (p, ChannelType::plugin, d.name.toStdString());
        p.editChannel (made)->plugin = refTo (d);
    });
    selectChannel (made);
    showPlugin (made);
    return made;
}

void Session::addPluginEffect (Id track, int slot, const juce::PluginDescription& d)
{
    store.edit ("Add " + d.name.toStdString(), [&] (Project& p) { setPlugin (p, track, slot, refTo (d)); });
    if (const auto* t = project().findMixerTrack (track)) showPlugin (t->slots[static_cast<std::size_t> (slot)].id);
}

const PluginRef* Session::pluginRef (Id owner) const
{
    for (auto& [id, ref] : pluginsOf (project())) if (id == owner) return ref;
    return nullptr;
}

juce::Array<juce::File> Session::pluginPresets (Id owner) const
{
    const auto* ref = pluginRef (owner);
    return ref != nullptr ? son::pluginPresets::list (pluginPresetsFolder, *ref) : juce::Array<juce::File>();
}

juce::Result Session::savePluginPreset (Id owner, const juce::String& name)
{
    const auto running = plugins.instance (owner);
    const auto* ref = pluginRef (owner);
    if (running == nullptr || ref == nullptr) return juce::Result::fail ("The plugin is not running.");
    const auto file = son::pluginPresets::fileFor (pluginPresetsFolder, *ref, name);
    if (file == juce::File()) return juce::Result::fail ("This name cannot be used for a file.");
    settlePlugins();
    auto copy = *pluginRef (owner);                  // settling can replace the project
    copy.state = running->state();                   // also what the plugin never announced
    if (const auto r = son::pluginPresets::save (copy, file); r.failed()) return r;
    const auto called = file.getFileNameWithoutExtension();
    if (copy.preset != called.toStdString())
        store.edit ("Preset name", [&] (Project& p) { if (auto* there = pluginOf (p, owner)) there->preset = called.toStdString(); });
    setStatus ("saved preset " + called);
    return juce::Result::ok();
}

juce::Result Session::loadPluginPreset (Id owner, const juce::File& file)
{
    if (plugins.instance (owner) == nullptr || pluginRef (owner) == nullptr) return juce::Result::fail ("The plugin is not running.");
    settlePlugins();                                 // so that undo returns to what was heard until now
    auto wanted = *pluginRef (owner);
    if (const auto r = son::pluginPresets::load (file, wanted); r.failed()) return r;
    store.edit ("Preset " + wanted.preset, [&] (Project& p) { if (auto* there = pluginOf (p, owner)) *there = wanted; });
    setStatus ("preset " + file.getFileNameWithoutExtension());
    return juce::Result::ok();
}

juce::Result Session::stepPluginPreset (Id owner, int by)
{
    const auto files = pluginPresets (owner);
    if (files.isEmpty()) { setStatus ("no presets saved for this plugin yet"); return juce::Result::ok(); }
    const auto now = juce::String::fromUTF8 (pluginRef (owner)->preset.c_str());
    int at = by > 0 ? -1 : files.size();             // without one, start from the first or the last
    for (int i = 0; i < files.size(); ++i) if (files[i].getFileNameWithoutExtension() == now) at = i;
    return loadPluginPreset (owner, files[(at + by + files.size()) % files.size()]);
}

// ---- files ----------------------------------------------------------------

juce::String Session::title() const
{
    return (currentFile == juce::File() ? juce::String ("Untitled") : currentFile.getFileNameWithoutExtension()) + (store.isDirty() ? " *" : "");
}

void Session::newProject()
{
    stop();
    recovery.clear();
    kept = {};
    currentFile = juce::File();
    playSong = false;
    plugins.beginProject();
    trackInputs.clear();
    picked.reset();
    store.replace (makeDefaultProject());
    forgetProject();
    listeners.call (&Listener::selectionChanged);
    setStatus ("new project");
}

juce::Result Session::open (const juce::File& file)
{
    const bool isSession = file.hasFileExtension (sessionFile::extension);
    sessionFile::Content c;
    if (! isSession) c.timeline.states.emplace_back();
    if (const auto r = isSession ? sessionFile::load (file, c) : projectFile::load (file, c.timeline.states.front()); r.failed()) return r;
    install (std::move (c.timeline), file, false);
    if (isSession)
    {
        playSong = c.songMode;
        selectedPattern = c.pattern;
        selectedChannel = c.channel;
        selectedMixerTrack = c.mixerTrack;
        validateSelection();
        for (auto& [track, inputs] : c.inputs) if (project().findTrack (track) != nullptr) trackInputs[track].inputs = inputs;
        engine.metronome = c.metronome;
        engine.countInEnabled = c.countIn;
        rebuildPlan();
        seek (std::min (c.position, playSong ? songLength (project()) : currentPatternLength()));
        listeners.call (&Listener::projectChanged);
        listeners.call (&Listener::selectionChanged);
        if (restoreView) restoreView (c.view);
    }
    recovery.clear();
    kept = {};
    rememberFile (file);
    setStatus ("opened " + file.getFileNameWithoutExtension() + without());
    return juce::Result::ok();
}

void Session::install (ProjectStore::Timeline t, const juce::File& file, bool unsaved)
{
    stop();
    samples.forgetMissing();
    currentFile = file;
    playSong = ! t.states[t.now].clips->empty();
    plugins.beginProject();
    trackInputs.clear();
    picked.reset();
    store.replace (std::move (t));
    if (unsaved) store.amend ([] (Project&) {}, true);
    forgetProject();
    listeners.call (&Listener::selectionChanged);
}

juce::String Session::without() const
{
    juce::StringArray problems;
    for (auto& [owner, ref] : pluginsOf (project())) if (const auto text = plugins.problem (owner); text.isNotEmpty()) problems.addIfNotAlreadyThere (juce::String::fromUTF8 (ref->name.c_str()));
    for (auto& name : missingAudio()) problems.add (name);
    return problems.isEmpty() ? juce::String() : ", without " + problems.joinIntoString (", ");
}

// ---- recovery -------------------------------------------------------------

void Session::pollRecovery()
{
    if (const auto problem = recovery.takeError(); problem.isNotEmpty() && ! std::exchange (recoveryFailed, true)) setStatus ("no recovery copy of your work could be kept: " + problem);
    const bool recording = recorder.active() && recorder.section();
    if (! store.isDirty() && ! recording && take.empty()) { recovery.clear(); kept = {}; return; }
    const Kept now { store.changes(), take.size(), recording ? recorder.allSections().size() : 0 };
    if (now == kept) return;
    // Audio on disk is worth nothing without knowing where it belongs, so that is written down at once.
    const auto time = juce::Time::getMillisecondCounterHiRes();
    if (now.sections <= kept.sections && kept.changes != 0 && time - keptAt < recoveryIntervalMs) return;
    kept = now;
    keptAt = time;
    auto copy = project();
    addTakenNotes (copy);
    std::optional<Recovery::Recording> audio;
    if (recording)
    {
        audio.emplace();
        audio->lag = recordingLag;
        audio->result.rate = recorder.sampleRate();
        audio->result.sections = recorder.allSections();
        for (auto& s : recorder.sources()) audio->result.takes.push_back ({ s.track, s.file });
    }
    recovery.keep (currentFile, currentFile == juce::File() ? juce::String ("Untitled") : currentFile.getFileNameWithoutExtension(), std::move (copy), std::move (audio));
}

bool Session::savedSince (const Recovery::Copy& c) { return c.project.existsAsFile() && c.project.getLastModificationTime() > c.saved; }

juce::Result Session::recover (const juce::String& id)
{
    Recovery::Copy copy;
    Project p;
    std::optional<Recovery::Recording> audio;
    if (const auto r = recovery.read (id, copy, p, audio); r.failed()) return r;
    const bool placed = audio && placeRecording (p, audio->result, audio->lag);
    // [Save] writes over the project it came from, unless that would undo a later save.
    const bool sameFile = copy.project != juce::File() && copy.project.getParentDirectory().isDirectory() && ! savedSince (copy);
    ProjectStore::Timeline t;
    t.states.push_back (std::move (p));
    install (std::move (t), sameFile ? copy.project : juce::File(), true);
    recovery.adopt (id);
    kept = {};
    setStatus ("recovered " + copy.title + (placed ? " and the recording that was cut off" : "") + "; save it to keep it" + without());
    return juce::Result::ok();
}

juce::StringArray Session::missingAudio() const
{
    std::set<std::string> used;
    for (auto& c : *project().clips) if (c.isAudio()) used.insert (c.audio.source);
    juce::StringArray names;
    for (auto& path : used)
        if (const auto file = juce::File::createFileWithoutCheckingPath (juce::String::fromUTF8 (path.c_str())); ! file.existsAsFile()) names.add (file.getFileName());
    return names;
}

void Session::forgetProject()
{
    std::set<std::string> used;
    for (auto& c : project().channels) for (auto* s : soundsOf (*c)) used.insert (*s);
    for (auto& c : *project().clips) used.insert (c.audio.source);
    samples.keepOnly (used);
    stretcher.clear();
    rebuildPlan();
}

juce::Result Session::save (const juce::File& file)
{
    settlePlugins();
    std::map<std::string, std::string> collected;
    if (file.hasFileExtension (sessionFile::extension))
    {
        sessionFile::Content c { store.timeline(), selectedPattern, selectedChannel, selectedMixerTrack, playSong, engine.metronome, engine.countInEnabled,
                                 static_cast<Tick> (engine.positionTicks()), {}, viewState ? viewState() : juce::var() };
        for (auto& [track, input] : trackInputs) c.inputs[track] = input.inputs;
        if (const auto r = sessionFile::save (c, file, &collected); r.failed()) return r;
    }
    else if (const auto r = projectFile::save (project(), file, &collected); r.failed()) return r;
    currentFile = file;
    // From here on the project uses its own copies, so the originals may go away.
    std::erase_if (collected, [] (auto& c) { return c.first == c.second; });
    for (auto& [from, to] : collected) samples.moved (from, to);
    if (picked) if (const auto it = collected.find (picked->audio.source); it != collected.end()) picked->audio.source = it->second;
    if (! collected.empty())
        store.amend ([&] (Project& p)
        {
            for (auto& c : p.channels)
                for (std::size_t i = 0; i < 2; ++i) if (const auto it = collected.find (*soundsOf (*c)[i]); it != collected.end()) *soundsOf (c.write())[i] = it->second;
            if (std::any_of (p.clips->begin(), p.clips->end(), [&] (auto& c) { return collected.contains (c.audio.source); }))
                for (auto& c : p.clips.write()) if (const auto it = collected.find (c.audio.source); it != collected.end()) c.audio.source = it->second;
            for (auto& [from, to] : collected) moveSound (p, from, to);
        }, false);
    store.markSaved();
    recovery.clear();
    kept = {};                                     // a recording in progress still needs one
    rememberFile (file);
    setStatus ("saved " + file.getFullPathName());
    return juce::Result::ok();
}

juce::Result Session::exportFolder (const juce::File& file)
{
    settlePlugins();
    if (const auto r = projectFile::save (project(), file); r.failed()) return r;
    setStatus ("exported " + file.getFullPathName());
    return juce::Result::ok();
}

void Session::rememberFile (const juce::File& file)
{
    recentFiles.addFile (file);
    settings->setValue ("recent", recentFiles.toString());
}

void Session::startExport (const juce::File& file, int bits, RenderRange range, int repeats)
{
    if (isExporting()) return;
    RenderOptions o;
    o.repeats = repeats;
    if (auto* device = devices.getCurrentAudioDevice()) o.sampleRate = device->getCurrentSampleRate();
    exportCancelled = false;
    exportProgress = 0;
    exportTarget = file;
    for (auto& p : exportPeaks) p = 0;
    o.heard = [this] (float share, float peak)
    {
        auto& at = exportPeaks[std::min (exportPeaks.size() - 1, static_cast<std::size_t> (share * static_cast<float> (exportPeaks.size())))];
        at = std::max (at.load(), peak);
    };
    o.progress = [this] (float p) { exportProgress = p; return ! exportCancelled; };
    // The export gets plugins of its own, with the same settings, so editing and playback can go on while it renders.
    settlePlugins();
    exportPlugins.clear();
    for (auto& [owner, ref] : pluginsOf (project()))
        if (const auto description = plugins.instance (owner) != nullptr ? catalog.find (*ref) : std::nullopt)
        {
            juce::String error;
            const auto copy = PluginInstance::create (*description, o.sampleRate, true, error);
            if (copy == nullptr) { exportPlugins.clear(); if (onExportFailed) onExportFailed (juce::String::fromUTF8 (ref->name.c_str()) + " could not be loaded for the export: " + error); return; }
            copy->setState (*ref->state);
            copy->prepare (o.sampleRate);           // settings can change its latency
            exportPlugins[owner] = copy;
        }
    // Playback and editing go on while the export waits for files and stretched clips.
    const auto missing = range == RenderRange::pattern ? juce::StringArray() : missingAudio();
    const auto without = missing.isEmpty() ? juce::String() : ", without " + missing.joinIntoString (", ");
    exportProject = project();
    if (range == RenderRange::pattern) exportProject->clips = Clips {};      // a pattern plays none of them
    startWhenReady = [this, file, bits, o, without, range, pattern = selectedPattern]
    {
        auto plan = planForExport (*exportProject, range, pattern, [this] (const std::string& s)
        {
            const auto cached = samples.get (s);
            return cached != nullptr ? cached : samples.load (s);
        }, o.sampleRate, [this] (Id owner) { const auto it = exportPlugins.find (owner); return it != exportPlugins.end() ? it->second : nullptr; },
        [this] (const SamplePtr& sample, double stretch, double semitones) { return stretcher.get ({ sample, stretch, semitones }); });
        exportJob = std::async (std::launch::async, [this, file, bits, o, without, plan = std::move (plan)]() mutable -> ExportResult
        {
            try
            {
                const juce::ScopedNoDenormals noDenormals;
                const auto audio = renderPlan (std::move (plan), o);
                if (exportCancelled) return { juce::Result::ok(), "export cancelled" };
                const float peak = audio.peak();
                const auto r = writeWav (audio, file, bits);
                return { r, "exported " + file.getFileName() + ", peak " + juce::String (juce::Decibels::gainToDecibels (peak), 1) + " dB"
                                + (peak > 1.0f ? (bits == 32 ? " (over 0 dB)" : " (over 0 dB, clipped)") : "") + without };
            }
            catch (const std::exception&) { return { juce::Result::fail ("There is not enough memory to export this much audio."), {} }; }
        });
    };
    rebuildPlan();                                  // asks for what the export needs
    pollExport();
}

void Session::pollExport()
{
    if (startWhenReady)
    {
        stretcher.poll();
        const auto finish = [this] (const juce::String& text) { startWhenReady = {}; exportProject.reset(); exportPlugins.clear(); setStatus (text); };
        if (exportCancelled) { finish ("export cancelled"); return; }
        bool loading = false;
        for (auto& c : *exportProject->clips)
            if (c.isAudio() && samples.get (c.audio.source) == nullptr && samples.status (c.audio.source) == SampleLibrary::Status::loading) loading = true;
        for (auto& c : exportProject->channels)
            if (c->type == ChannelType::sampler && c->sampler.stretches() && samples.get (c->sampler.source) == nullptr && samples.status (c->sampler.source) == SampleLibrary::Status::loading) loading = true;
        float progress = 0;
        int count = 0, working = 0;
        for (auto& key : stretchesOf (*exportProject))
        {
            ++count;
            const auto status = stretcher.status (key);
            if (status == Stretcher::Status::failed)
            {
                const juce::String why ("A stretched clip could not be made: the result is too long, or there is not enough memory.");
                finish (why);
                if (onExportFailed) onExportFailed (why);
                return;
            }
            working += status == Stretcher::Status::working ? 1 : 0;
            progress += status == Stretcher::Status::working ? stretcher.progress (key) : 1.0f;
        }
        if (loading || working > 0)
        {
            const auto text = loading ? juce::String ("export waits for files to load") : "stretching clips for the export " + juce::String (juce::roundToInt (100.0f * progress / static_cast<float> (count))) + "%";
            if (text != statusText) setStatus (text);
            return;
        }
        std::exchange (startWhenReady, {})();
        exportProject.reset();
    }
    if (! exportJob.valid()) return;
    if (exportJob.wait_for (std::chrono::seconds (0)) != std::future_status::ready)
    {
        const auto text = "exporting " + juce::String (juce::roundToInt (exportProgress * 100.0f)) + "%";
        if (text != statusText) setStatus (text);
        return;
    }
    const auto done = exportJob.get();
    exportPlugins.clear();                          // plugins must go away on this thread
    setStatus (done.result.wasOk() ? done.message : done.result.getErrorMessage());
    if (done.result.failed() && onExportFailed) onExportFailed (done.result.getErrorMessage());
}

void Session::setStatus (const juce::String& s)
{
    statusText = s;
    listeners.call (&Listener::statusChanged);
}

// ---- devices --------------------------------------------------------------

void Session::audioDeviceIOCallbackWithContext (const float* const* input, int numInputs, float* const* output, int numOutputs, int numSamples,
                                                const juce::AudioIODeviceCallbackContext&)
{
    const juce::ScopedNoDenormals noDenormals;
    engine.process (output, numOutputs, numSamples, input, numInputs);
    previewer.render (output, numOutputs, numSamples, deviceRate.load (std::memory_order_relaxed));
}

void Session::audioDeviceAboutToStart (juce::AudioIODevice* device) { deviceRate = device->getCurrentSampleRate(); engine.setSampleRate (deviceRate); }

void Session::audioDeviceError (const juce::String& message)
{
    juce::MessageManager::callAsync ([weak = juce::WeakReference<Session> (this), message]
    {
        if (weak != nullptr) weak->setStatus ("audio device problem: " + message);
    });
}

void Session::handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage& m)
{
    if (m.isNoteOn())                 noteOn (m.getNoteNumber(), m.getFloatVelocity());
    else if (m.isNoteOff())           noteOff (m.getNoteNumber());
    else if (m.isPitchWheel())        bendWheel (static_cast<float> (m.getPitchWheelValue() - 8192) / 8192.0f);
    else if (m.isControllerOfType (1)) modulationWheel (static_cast<float> (m.getControllerValue()) / 127.0f);
    else if (m.isAllNotesOff() || m.isAllSoundOff()) send ({ EngineCommand::Type::allNotesOff });
}

void Session::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (const auto xml = devices.createStateXml()) settings->setValue ("audioDevice", xml.get());
    const auto setup = devices.getAudioDeviceSetup();
    const bool newInput = setup.inputDeviceName != std::exchange (inputInUse, setup.inputDeviceName);
    if (setup.inputDeviceName.isNotEmpty())
    {
        settings->setValue ("audioInput", setup.inputDeviceName);
        if (! setup.inputChannels.isZero()) settings->setValue ("audioInputChannels", setup.inputChannels.toString (2));
        else if (newInput) openInputs();            // an input chosen in the settings comes without channels
    }
    if (auto* d = devices.getCurrentAudioDevice())
        setStatus (d->getName() + ", " + juce::String (d->getCurrentSampleRate() / 1000.0, 1) + " kHz, " + juce::String (d->getCurrentBufferSizeSamples()) + " samples");
}
} // namespace son
