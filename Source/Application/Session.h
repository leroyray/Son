#pragma once
#include "../Audio/AudioRecorder.h"
#include "../Audio/Engine.h"
#include "../Audio/Previewer.h"
#include "../Audio/SampleLibrary.h"
#include "../Audio/Stretcher.h"
#include "../Export/OfflineRenderer.h"
#include "../PianoRoll/Scales.h"
#include "../Plugins/PluginHost.h"
#include "../Project/ProjectStore.h"
#include "../Project/Recovery.h"
#include "../Project/SessionFile.h"
#include <juce_audio_devices/juce_audio_devices.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include <future>
#include <mutex>
#include <optional>

namespace son
{
/** The application behind the UI: one open project, the engine that plays it,
    the audio and MIDI devices, and file operations. Message thread, except for
    the device callbacks. */
class Session final : private juce::AudioIODeviceCallback,
                      private juce::MidiInputCallback,
                      private juce::ChangeListener,
                      private juce::Timer
{
public:
    struct Options
    {
        bool openDevices = true;
        juce::File settingsFile;
        juce::File pluginScanner {};                 // default: next to the application
        std::optional<juce::FileSearchPath> pluginFolders {};   // default: where this system keeps VST3 plugins
        int pluginTimeoutMs = 120000;
        juce::File recordings {};                    // where unsaved projects record to; default: Music/Son Recordings
        int recoveryIntervalMs = 10000;              // the most work that a crash can take, in time
    };
    struct Listener
    {
        virtual ~Listener() = default;
        virtual void projectChanged() {}
        virtual void selectionChanged() {}
        virtual void statusChanged() {}
    };

    explicit Session (const Options&);
    ~Session() override;

    // Project and selection
    ProjectStore store;
    [[nodiscard]] const Project& project() const noexcept { return store.get(); }
    [[nodiscard]] Id pattern() const noexcept { return selectedPattern; }
    [[nodiscard]] Id channel() const noexcept { return selectedChannel; }
    void selectPattern (Id);
    void selectChannel (Id);
    /** An audio clip that the playlist's draw tool makes copies of, instead of placing the selected pattern.
        It is a copy itself, so it outlives the clip it came from. Selecting any pattern puts it down. */
    [[nodiscard]] const std::optional<Clip>& pickedClip() const noexcept { return picked; }
    void pickClip (const Clip&);
    void addListener (Listener* l) { listeners.add (l); }
    void removeListener (Listener* l) { listeners.remove (l); }

    // Transport
    void togglePlay();
    void stop();
    void toggleRecord();
    void seek (Tick);
    [[nodiscard]] bool isPlaying() const noexcept { const auto s = engine.state(); return s == TransportState::playing || s == TransportState::countIn; }
    [[nodiscard]] Tick currentPatternLength() const;
    /** Song mode plays the playlist; otherwise the selected pattern loops. */
    [[nodiscard]] bool songMode() const noexcept { return playSong; }
    void setSongMode (bool);
    /** Where the selected pattern is playing, in its own ticks, or -1 when it is not under the playhead. */
    [[nodiscard]] double patternPosition() const;
    void seekInPattern (Tick);

    // Automation
    [[nodiscard]] std::optional<TargetInfo> findTarget (const AutomationTarget&) const;
    [[nodiscard]] std::vector<AutomationTarget> targetsOf (Id owner) const;
    /** Where automation holds a control right now, 0 to 1. Empty while the control decides for itself. */
    [[nodiscard]] std::optional<float> automatedPosition (const AutomationTarget&) const;
    /** The clip that moves this control at the playhead, or else its first one; 0 if there is none. */
    [[nodiscard]] Id automationClip (const AutomationTarget&) const;
    /** Shows the control's automation, after adding a clip for it if it has none. */
    void automate (const AutomationTarget&);
    std::function<void (Id clip)> showAutomation;   // set by the UI

    // Recording and importing audio
    struct TrackInput { InputPair inputs { 0, -1 }; bool armed = false, monitor = false; };
    [[nodiscard]] TrackInput trackInput (Id track) const { const auto it = trackInputs.find (track); return it != trackInputs.end() ? it->second : TrackInput {}; }
    /** Opens the audio input if it is needed for the first time. Says what is wrong if that fails. */
    juce::Result setTrackInput (Id track, TrackInput);
    [[nodiscard]] juce::StringArray inputNames() const;
    [[nodiscard]] float inputLevel (InputPair) const;
    [[nodiscard]] const AudioRecorder& audioRecorder() const noexcept { return recorder; }
    /** Extra milliseconds by which recordings move earlier, on top of what the audio device reports. */
    [[nodiscard]] double recordingOffsetMs() const { return settings->getDoubleValue ("recordingOffset"); }
    void setRecordingOffsetMs (double ms) { settings->setValue ("recordingOffset", juce::jlimit (-500.0, 500.0, ms)); }
    void pollRecording();                           // called by the timer
    /** Puts files into the playlist, one below the other. Without a track, each goes to the first that has room.
        `made` receives the clips; the result tells which files could not be used. */
    juce::Result importAudio (const juce::Array<juce::File>&, Id track, Tick at, std::set<Id>& made);
    /** What a clip plays now, for drawing and measuring. */
    [[nodiscard]] ClipAudio clipAudio (const AudioRegion&);
    /** How stretching is getting on, in a few words. Empty once it is finished. */
    [[nodiscard]] juce::String stretchProgress (const AudioRegion&);
    Stretcher stretcher;
    /** Points every clip that uses a file to another one. */
    juce::Result replaceAudioFile (const std::string& source, const juce::File&);

    // Sounds
    /** Plays the beginning of a file or built-in sound once it is decoded. `shown` receives it, or null if it cannot be read. */
    void preview (const std::string& source, std::function<void (SamplePtr)> shown = {});
    void stopPreview();
    [[nodiscard]] float previewProgress() const noexcept { return previewer.progress(); }
    [[nodiscard]] const std::string& previewSource() const noexcept { return previewing; }
    static constexpr double previewSeconds = 60.0;
    /** A new sampler channel that plays this sound. The result is the channel. */
    Id addSampler (const std::string& source);
    /** Gives a sampler another sound. Its settings stay, but not what belonged to the old sound's timing. */
    void loadSample (Id channel, const std::string& source);
    [[nodiscard]] static juce::String soundName (const std::string& source);
    /** The project uses this file or built-in sound already, or it is audio that Son can read, judging by its name. */
    [[nodiscard]] bool isSound (const juce::String& source) const;

    // Playing the selected channel live
    void noteOn (int pitch, float velocity);
    void noteOff (int pitch);
    /** The wheels beside a keyboard, heard by a synth. */
    void bendWheel (float minusOneToOne);
    void modulationWheel (float zeroToOne);
    [[nodiscard]] const SynthEngine* synthEngine (Id id) const { return builder.synth (id); }
    [[nodiscard]] std::shared_ptr<const SynthTables> synthTables (Id id) const { return builder.synthTables (id); }
    const juce::File presetsFolder;                 // the user's own synth sounds

    const juce::File effectPresetsFolder;           // and those for built-in effects

    // Files
    void newProject();
    /** Opens a session where it was left, or a project. */
    juce::Result open (const juce::File&);
    /** Saves a session, with its history, or only the project if the file's name says so. */
    juce::Result save (const juce::File&);
    /** Writes a project folder to pass on, and goes on with what is open. */
    juce::Result exportFolder (const juce::File&);
    const juce::File sessionsFolder;                // where the application keeps sessions
    /** What the windows want a session to remember, and how they get it back. Set by the UI. */
    std::function<juce::var()> viewState;
    std::function<void (const juce::var&)> restoreView;
    /** Renders in the background. Status shows progress; errors arrive through onExportFailed. */
    void startExport (const juce::File&, int bits, RenderRange, int repeats);
    void cancelExport() { exportCancelled = true; }
    [[nodiscard]] bool isExporting() const noexcept { return exportJob.valid() || startWhenReady; }
    void pollExport();                              // called by the timer
    [[nodiscard]] float exportShare() const noexcept { return exportProgress; }
    [[nodiscard]] const juce::File& exportFile() const noexcept { return exportTarget; }
    /** How loud the export is along its length, as far as it has come. */
    [[nodiscard]] std::array<float, 256> exportedPeaks() const { std::array<float, 256> a {}; for (std::size_t i = 0; i < a.size(); ++i) a[i] = exportPeaks[i]; return a; }
    std::function<void (const juce::String&)> onExportFailed;
    [[nodiscard]] juce::File projectFile() const { return currentFile; }
    [[nodiscard]] juce::String title() const;
    juce::RecentlyOpenedFilesList recentFiles;

    // Recovery after a crash
    Recovery recovery;
    /** Opens a copy that was left behind, as unsaved work. */
    juce::Result recover (const juce::String& id);
    /** The project was saved again after this copy was made. */
    [[nodiscard]] static bool savedSince (const Recovery::Copy&);
    void pollRecovery();                            // called by the timer

    // Plugins
    PluginCatalog catalog;
    PluginHost plugins { catalog };
    /** Adds the plugin and opens its window. The result is the new channel, or 0. */
    Id addPluginChannel (const juce::PluginDescription&);
    void addPluginEffect (Id track, int slot, const juce::PluginDescription&);
    /** Shows a plugin's own window. Set by the UI. */
    std::function<void (Id owner)> openPluginWindow;
    const juce::File pluginPresetsFolder;           // the user's own presets, a folder for each plugin
    /** The plugin of a channel or effect slot as the project has it; null when there is none. */
    [[nodiscard]] const PluginRef* pluginRef (Id owner) const;
    [[nodiscard]] juce::Array<juce::File> pluginPresets (Id owner) const;
    /** Keeps the plugin's present settings as a preset, in place of one with the same name. */
    juce::Result savePluginPreset (Id owner, const juce::String& name);
    /** Gives the plugin a preset's settings, as one undo step. */
    juce::Result loadPluginPreset (Id owner, const juce::File&);
    /** Loads the next one by name, or with -1 the one before. */
    juce::Result stepPluginPreset (Id owner, int by);
    /** Writes what was changed inside plugins into the project. Call before copying or saving anything that holds a plugin. */
    void settlePlugins() { takePluginChanges (true); }
    void pollPlugins();                             // called by the timer

    void setStatus (const juce::String&);
    [[nodiscard]] juce::String status() const { return statusText; }
    [[nodiscard]] float takeChannelPeak (Id id) { return builder.takePeak (id); }
    [[nodiscard]] std::pair<float, float> takeTrackPeaks (Id id) { return builder.mixer.takePeaks (id); }
    [[nodiscard]] float gainReduction (Id effect) const { return builder.mixer.reduction (effect); }
    void watchTrackScope (Id track, bool on) { builder.mixer.watchScope (track, on); }
    bool readTrackScope (Id track, std::array<float, TrackScope::size>& to) const { return builder.mixer.readScope (track, to); }
    [[nodiscard]] double sampleRate() const noexcept { return deviceRate; }
    [[nodiscard]] Id mixerTrack() const noexcept { return selectedMixerTrack; }
    void selectMixerTrack (Id);

    Engine engine;
    SampleLibrary samples;
    juce::AudioDeviceManager devices;
    std::unique_ptr<juce::PropertiesFile> settings;

private:
    void rebuildPlan();
    [[nodiscard]] std::set<Stretcher::Key> stretchesOf (const Project&);
    void takePluginChanges (bool everything);
    void showPlugin (Id owner);
    static PluginCatalog::Options catalogOptions (const Options&);
    void validateSelection();
    int addTakenNotes (Project&) const;            // returns how many had no place
    void commitRecording();
    void install (ProjectStore::Timeline, const juce::File&, bool unsaved);
    [[nodiscard]] juce::String without() const;    // names what could not be loaded
    bool startAudioRecording();
    void finishAudioRecording();
    juce::Result openInputs();
    void forgetProject();
    [[nodiscard]] juce::StringArray missingAudio() const;  // names of files that clips use and that are not there
    void send (const EngineCommand&);
    void rememberFile (const juce::File&);
    [[nodiscard]] std::optional<Tick> songToPattern (Tick songTick) const;

    void audioDeviceIOCallbackWithContext (const float* const*, int, float* const* output, int numOutputs, int numSamples,
                                           const juce::AudioIODeviceCallbackContext&) override;
    void audioDeviceAboutToStart (juce::AudioIODevice*) override;
    void audioDeviceStopped() override {}
    void audioDeviceError (const juce::String&) override;
    void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage&) override;
    void changeListenerCallback (juce::ChangeBroadcaster*) override;
    void timerCallback() override;

    PlanBuilder builder;
    Previewer previewer;
    std::string previewing;                        // the sound last heard that way
    std::uint32_t previewCount = 0;                // of the last one asked for; older ones that arrive late are dropped
    juce::ListenerList<Listener> listeners;
    std::mutex commandMutex;                       // serialises MIDI and message threads; the audio thread never takes it
    std::atomic<Id> liveChannel { 0 };
    std::atomic<float> bendPosition { 0 }, modulationPosition { 0 };
    Id selectedPattern = 0, selectedChannel = 0, selectedMixerTrack = kMasterId;
    std::atomic<double> deviceRate { 48000.0 };    // written by the device, read when plans are built
    double builtRate = 0;
    std::optional<Clip> picked;
    std::vector<RecordedNote> take;
    AudioRecorder recorder;
    std::map<Id, TrackInput> trackInputs;
    std::array<float, Engine::maxMeteredInputs> inputLevels {};
    juce::File recordingsFolder;
    juce::String inputInUse;
    int mixLatency = 0;                            // samples the mixer adds to everything that is heard
    double recordingLag = 0;                       // seconds from a sound being played to its answer being recorded
    std::uint32_t lastLoop = 0;
    juce::File currentFile;
    juce::String statusText;
    struct Kept { std::uint64_t changes = 0; std::size_t notes = 0, sections = 0; bool operator== (const Kept&) const = default; };
    Kept kept;                                     // what the recovery copy holds
    double keptAt = 0;
    bool recoveryFailed = false;
    int recoveryIntervalMs;
    bool useDevices, playSong = false;
    struct ExportResult { juce::Result result; juce::String message; };
    std::atomic<bool> exportCancelled { false };
    std::atomic<float> exportProgress { 0 };
    std::array<std::atomic<float>, 256> exportPeaks {};
    juce::File exportTarget;
    std::future<ExportResult> exportJob;
    std::map<Id, std::shared_ptr<PluginInstance>> exportPlugins;   // copies that only the export uses
    std::optional<Project> exportProject;           // as it was when the export was asked for
    std::function<void()> startWhenReady;           // an export that waits for files and stretched clips
    juce::String pluginProgress;
    int ticksWithoutDevice = 0;
    juce::ThreadPool previewLoader { juce::ThreadPoolOptions {}.withThreadName ("Preview").withNumberOfThreads (1) };   // last, so it stops first
    JUCE_DECLARE_WEAK_REFERENCEABLE (Session)
};
} // namespace son
