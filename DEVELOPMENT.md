# Son: development guide

Son is a native, pattern-based DAW in C++20 and JUCE 8. "Son" is a working name taken from the folder.

## Build and run (Windows)

Needs Visual Studio 2022 with the "Desktop development with C++" workload, CMake 3.24+ and Git. From the project folder:

    scripts\build.bat Release
    build-Release\Source\Son_artefacts\Release\Son.exe

The first build compiles JUCE and takes several minutes. Later builds take seconds. Set `JOBS` to change how many files compile at once (default 3, chosen for 8 GB of RAM).

| Task | Command |
|---|---|
| Installer and zip | `scripts\package.bat` builds Son and puts both into `dist\`. Needs Inno Setup 6. |
| Draw the icon again | `python scripts\make_icon.py`, then build |
| All tests | `ctest --test-dir build-Release -j3 --output-on-failure` |
| Audio load and playlist benchmarks | `build-Release\Tests\son_tests.exe "[bench]"` |
| AddressSanitizer | `scripts\build.bat Asan son_tests`, then `ctest --test-dir build-Asan -j2` from a VS x64 command prompt (it supplies the ASan DLL) |
| ASIO | add `-DSON_ASIO=ON` when configuring (never built or tested so far) |
| Try the VST3 plugins installed on this computer | `build-Release\Tests\son_tests.exe "[installed]"`. Set `SON_PLUGIN` to part of a name to try only some, and `SON_CATALOG` to a file path to keep the scan. |
| Look at the windows of installed plugins | set `SON_CATALOG` to a saved scan, then run `son_tests.exe "[windows]"` |
| UI pictures | set `SON_SNAPSHOTS` to an existing folder, then run the tests |

macOS and Linux (written to be portable, **never built there yet**): `cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release && cmake --build build`. Add `-DSON_TSAN=ON` for ThreadSanitizer, which MSVC does not have.

## Status

Milestones follow the project brief.

| # | Milestone | State |
|---|---|---|
| 1 | Foundation: window, engine, transport, devices, undo | Done |
| 2 | Sequencing: channel rack, steps, patterns, piano roll, MIDI in | Done except the items listed below |
| 3 | Arrangement: playlist, pattern, audio and automation clips, song mode, loop region, markers | Done, except the items listed below |
| 4 | Mixer: tracks, routing, sends, sidechain, ten slots per track, 15 effects, effect chains, delay compensation | Done, except the items listed below |
| 5 | VST3 hosting: out-of-process scan, instruments, effects, editors, state, sidechain | Done, except the items listed below |
| 6 | Automation, audio recording and editing, stretch, more instruments | Audio recording, clip editing, time-stretching, pitch-shifting and automation done, except the items listed below. More instruments are not started. |
| 7 | Autosave and recovery, full export, layouts, installers | Autosave, recovery and the Windows installer done. The rest is not started. |

Milestone 3 items still to do: MIDI clips separate from patterns, instrument and group tracks, folders, track locking, joining pattern clips, a time ruler next to the bar ruler.

Milestone 2 items still to do: paint and zoom tools, pan/pitch-bend/mod/CC lanes, chord and arpeggiator tools, pattern chaining, `.mid` import and export, MIDI learn, MIDI output and clock, choice of step resolution, MIDI-channel filtering.

Milestone 4 items still to do: other hardware outputs for a track, sidechains into the other built-in effects.

Milestone 5 items still to do: AU on macOS, extra plugin outputs on their own mixer tracks, running a plugin in its own process, listing the presets that come with a plugin outside its own window.

Milestone 6 items still to do: tempo automation, recording knob movements as automation, choosing several points at once, curves with two handles (a line has one bend), a waveform editor that writes changes into the file (cut, paste, silence, save as new sample), streaming long files from disk, more instruments.

Milestone 7 items still to do: full export, several named layouts, project templates, a project archive, an installer for macOS, signing.

Nothing unfinished is shown in the UI.

### Known limitations

- Live MIDI notes start at the next audio block, not at their exact arrival time (at most one buffer late).
- Swing moves steps, not piano roll notes.
- A pattern has at most 256 steps (16 bars of 4/4). Clicking grey steps only makes it longer; the steps menu makes it shorter. Clips already in the playlist keep their length when their pattern grows.
- The synth has three oscillators, one filter and the modules of a classic wavetable synth. Not there: multisample, granular and spectral oscillators, a second filter, an arpeggiator or clip player, effect buses, convolution, bode and utility effects, microtuning, MPE, and reading other synths' preset files.
- Only oscillator C plays samples, one at a time, and without warps, though A and B can use it for theirs. Played far above its root note a sample is not band-limited, so very high keys can alias.
- A synth preset names its sample by its place on this computer and does not contain it. Projects copy it into their folder.
- The synth's wavetables have at most 256 frames of 2048 samples. Imported audio is cut into cycles of one length, found from its pitch. A file whose length is a multiple of 2048 samples is taken as a finished table.
- An LFO that is not used by the matrix still turns, but envelope 2 or 3 without a use keeps only rough time. One connected in the middle of a note can be off by a few milliseconds.
- Filter modes, oscillator warps and other choices change at once. Changing them while a note sounds can click.
- Old projects (before format 13) sound the same within about 0.4 dB in every part of the spectrum, with two differences: a glide runs along a slightly different curve, and the noise oscillator is up to 2 dB softer at the very top.
- Audio files load fully into memory, up to 30 minutes each. A stereo minute at 48 kHz takes 23 MB. Longer files are refused with a message. One recording is limited to 30 minutes too.
- Audio clips keep their own speed unless they are fitted to the tempo. When the tempo changes, unfitted clips keep their length in seconds, so they cover more or fewer bars.
- Each new stretch or pitch takes time to make: about 10 s for three minutes of stereo at 125 % and +2 semitones on an i5-4690S. Until it is ready the clip plays in time from the original file, at the wrong pitch. Every tempo change does this to all fitted clips.
- Stretched versions are held in memory and made again each time a project opens. Those in use have no memory limit. A result over 30 minutes is refused, and the clip says so.
- Drum hits lose some of their edge when stretched a lot. Pitch shifting also moves the formants, so voices sound smaller or larger.
- Son does not detect tempo. It reads "NNN bpm" in the file name or offers likely lengths in bars; there are no warp markers for audio whose tempo drifts.
- One playlist track plays at most 32 audio clips at the same moment.
- Recording takes one input or a pair per track, at the device's sample rate, as 24-bit WAV. A session remembers the input choice, but never that a track was armed or monitored.
- Undoing a recording removes the clip, not the file. Recordings of a project that was never saved stay in `Music/Son Recordings`, also after saving copies them into the project.
- MP3 import uses the decoder that comes with Windows or macOS.
- A held note is cut at the end of its clip. Starting playback in the middle of a note does not sound that note.
- Overlapping clips on one track all play. The one added last is drawn on top.
- The piano roll hides its velocity lane when the panel is short.
- Notes recorded in song mode go into the selected pattern, and only where a clip of it is playing.
- Automation plays in song mode only. Tempo, swing, mute and solo cannot be automated. Of the sampler, only pitch, filter cutoff and resonance can.
- Automated values change once per segment, at most every 64 samples (1.3 ms at 48 kHz), and glide with a time constant of 1.5 ms so that jumps do not click. Built-in effects smooth between segments; plugins get one value per segment.
- Attack, decay, sustain and release follow automation while a note sounds, so automating them can bend notes that are already playing.
- A plugin's settings hold their automated values while the song plays. Saving at that moment stores those values as the plugin's own. Outside its automation the plugin gets its own setting back.
- When a control is automated, moving its slider changes only its own value, which counts before the first automation clip and in pattern mode.
- Repeats of a looped curve shorter than 4 pixels are drawn without points; zoom in to edit them.
- Moving an effect to another slot starts it afresh, so a reverb or delay loses its tail. Removing one fades it out in a few milliseconds.
- A mixer track with no input stops being processed after about 7 seconds of silence.
- Delay times are limited to 6.1 seconds. Delay compensation is limited to 16000 samples per connection.
- Changing the sample rate restarts every effect.
- Plugins run inside Son, so one that crashes while playing takes Son down. One that crashes while **loading** is blocked on the next start.
- The first scan can take several minutes: big plugins need 20 to 45 seconds each, and one that does not answer is given up after 120.
- Loading a plugin freezes the window until it is ready. Big ones take many seconds, and an export loads its own copies.
- Plugins process 64 samples or fewer at a time. A few old plugins may use more CPU because of this.
- Only a plugin's first stereo output is used, and MIDI that a plugin sends out is ignored.
- Moving a plugin to another slot keeps it running and may click. Built-in effects crossfade.
- A plugin preset saved while automation is moving the plugin holds the automated values of that moment. The preset's name stays on show after its settings were changed.
- Plugin channels are processed even when silent, because Son cannot tell when a plugin has finished.
- Some plugins (Kontakt) write their settings differently each time. If such a plugin changes something without telling Son and the size of its settings stays the same, Son does not warn about unsaved changes. Saving still stores it.
- Autosave writes a separate recovery copy and never saves over the project itself. A crash can take up to 10 seconds of edits, or about a second of audio that is being recorded. The interval cannot be changed in the UI.
- A session also keeps copies of audio that only its undo history still uses, so its folder can be larger than the song needs.
- Scroll positions in the rack, mixer and browser are not part of a session.
- Sessions cannot be renamed or deleted inside Son. SHOW FOLDER in the list opens their folder.
- A recovery copy refers to audio files where they are. It does not contain them, so files deleted or moved since are missing after recovery. The undo history is not kept.
- Settings changed inside a plugin's window reach the recovery copy once the plugin has told Son about them, or not at all if it does not.
- Recovery after a power cut or a Windows shutdown relies on the same copy, but has not been tried.
- Export holds the whole song in memory (about 23 MB per minute at 48 kHz).
- The step grid, note grid and playlist have accessible names, but their individual cells are not exposed to screen readers.
- Shortcuts cannot be changed yet.
- MIDI hardware input, audio inputs, file drag-and-drop and unplugging an audio device are implemented but have not been tried with real hardware or a real mouse.

- The windows live inside the main window. They cannot be dragged out of it to a second screen; only plugin windows can.
- The mixer shows about seven tracks in its first place. Scroll, widen it, or double-click its title bar to see all fifteen.
- The sampler's TIME in STRETCH mode makes a new version of the sound in the background, like stretched clips. RESAMPLE works at once. Until it is ready the sound plays at its own length.
- The sampler's LFOs run in hertz and do not follow the tempo. There is no declick setting, crossfade between loop ends, or slicing.
- A loop without its own fade can click if its ends do not match.
- The browser searches the listed sound folders, not whole drives. It has stars but no tags, and cannot rename or delete files.
- Built-in drums can be dragged to the rack and the sampler, but not to the playlist, which takes files.
- The master has no send arrows, and tracks cannot be linked by dragging between strips; use the Routing row.

### The interface

| Window | Key | Notes |
|---|---|---|
| Playlist | F9 | New projects have 30 tracks. The wheel scrolls sideways, with Shift up and down, with Ctrl it zooms. Right-click or right-drag deletes clips. Clicking the name on top of an audio clip with the DRAW or CUT tool picks it up: DRAW then places copies of it, cut and shaped as it was, until a pattern is chosen. The small arrow in a clip's upper right corner has the rest: draw copies, edit pattern, make unique, colour, mute and more. The column beside it shows either the patterns (F5) or the audio clips (F2); the names on top switch, and the key of the list that is shown hides the column. The audio list has every imported or recorded file: click = hear, drag = place, the box in a row = the mixer track that all clips of the file go to, right-click = the rest. |
| Piano roll | F7 | The line at the bottom tells what is selected and what is under the mouse, and whose notes are dotted. |
| Channel rack | F6 | Light = on or off, with Ctrl = solo. Double-click a name for its sampler, synth or plugin window. Scroll sideways past the end of the pattern to reach grey steps; clicking one adds the note and makes the pattern longer by 4 steps, or by a bar if chosen in the steps menu. |
| Sampler | F8 | First page: the sound. Second page: envelope, LFO and filter for volume, panning, pitch and cutoff. Changing an envelope turns it on; the light beside its name turns it off. On the keys, left-click sets the root note and holding the right button plays. |
| Synth | F8 | Pages for the oscillators, effects, matrix and the rest; modulators and keyboard below. Drag a modulator (ENV, LFO, a macro, VELO, NOTE, MOD W...) onto a knob to connect them; the blue arc is how far it reaches and the dot where it is now. Alt-drag the knob to change the reach of the last one, right-click to remove one or to automate the knob. Click a wave for the whole table, drop audio on it to import, EDIT to draw it. Osc C also plays samples: press SAMPLE and drop a sound there, then drag its lines to set start, end and loop. In an LFO, double-click adds or removes a point. Double-click a macro's name to rename it. Your presets are `.sonsynth` files in "Synth presets" beside Son's settings. |
| Mixer | F11 | New projects have 15 tracks and nothing is routed to them. The meters run from -60 to +6 dB: blue up to -18, pink up to -6, white up to 0 and red above it (in the Koi theme). The line above a bar is the peak of the last moment. The number on top is the loudest peak so far, red once it went over 0 dB; click it to start again. |
| Equalizer | | Double-click an equalizer in the mixer's slots, or press OPEN below its curve. Drag a number to move its band, turn the wheel over it for its width, double-click it to make it flat. RESET, here, below the small curve in the mixer and in the slot's right-click menu, makes every band flat. The pink shape is what the track plays. |
| Effects | | Adding an effect opens its window; later double-click its slot, or press OPEN below the slots. Each has a picture of what it does, a dial for every setting (double-click = back to its default, right-click = automate), PRESETS, BYPASS and RESET. PRESETS, in the equalizer's window too, has the ones that come with Son, then your own, and "Save as...". Yours work in every project. They are `.soneffect` files in "Effect presets" beside Son's settings, in a folder for each effect. The mixer itself shows only the first six settings. |
| Distortion rack | | Four places for a distortion, a filter, a chorus and a speaker, each at most once. + ADD MODULE fills a place, a click on a module's name swaps it for another, the arrows move it and REMOVE takes it out. The sound goes from left to right. |
| Plugin window | | The line above the plugin's own editor holds your presets for it: click the name for the list, the arrows step through them, and the disk saves the present settings under a name. They work in every project. They are `.sonplugin` files in "Plugin presets" beside Son's settings, in a folder for each plugin. |
| Browser | F3 | Click = hear, double-click = add, drag = to the rack, sampler, mixer (effects) or playlist. |

Son always starts with only the playlist open (and the browser, if it was left open), at its last place but always reaching down to the bottom. The other windows keep their places for when they are opened. A toolbar button or key opens a window, brings it to the front, or closes it if it is there already. VIEW > "Put the windows back in place" restores the first arrangement, and VIEW > "Koi in the playlist" turns the koi off and leaves the dark background. Clicking the time switches between minutes and bars.

## Architecture

    Source/
      Utilities/    tick maths, lock-free queue, copy-on-write, platform calls
      Project/      Model (plain values), ProjectStore (undo), ProjectFile (JSON), SessionFile (a project with its history and surroundings), Recovery (copies of unsaved work)
      Sequencer/    RenderPlan: compiles a pattern or the song into what the engine plays; AudioClips plays files
      Automation/   curves, targets and which clip decides; curve editor
      Mixer/        effect tables and processing, track operations, mixer graph, mixer panel, equalizer window, window of the other effects
      Instruments/  voices, synth, sampler, synthesized drum kit
      Audio/        Engine (headless), SampleLibrary, AudioRecorder, Previewer
      Export/       offline rendering through the same Engine
      PianoRoll/    note operations, scales, editor
      Playlist/     clip operations, playlist editor
      Plugins/      plugin catalogue, host, one running plugin, editor windows, browser
      Scanner/      SonPluginScan, the separate program that opens plugins to identify them
      Application/  Session (devices, MIDI, files), entry point
      UI/           theme, light (characters, glow, waves, knobs), icons, controls, movable windows (Panel, Workspace), toolbar, browser, rack, sampler, koi pond
    Tests/          model, engine output, project file, plugin and UI tests
      Plugins/      a small VST3 for the tests, one that crashes and one that hangs

`son_core` has no GUI code. `son_ui` depends on it, never the reverse.

### Decisions

1. **Undo stores whole projects.** Channels and patterns are copy-on-write, so a step costs only what changed, and undo cannot disagree with an edit. A drag is one `beginGesture`/`endGesture` pair.
2. **The audio thread gets immutable plans.** The message thread builds a `RenderPlan` and publishes it with one atomic exchange. The audio thread returns the old plan through a queue, and the message thread frees it. Voices live in `ChannelRuntime`, shared between plans, so edits never cut sounding notes. A test counts heap calls inside `process()` and expects zero.
3. **Position is an anchor plus a sample count.** Timing never accumulates rounding error and does not depend on block size. Tests compare onsets to the exact sample for blocks of 1 to 2048.
4. **Every started note already has its end time.** Looping, editing or changing tempo cannot leave one stuck.
5. **One `describe()` per type drives both saving and loading**, so a field cannot be saved but forgotten on load. Saves go to a temporary file that then replaces the original.
6. **Playhead drawing.** On Windows, JUCE paints a strip one display refresh after it is requested. The playhead therefore draws one step behind its newest position; otherwise it would be invisible while moving.

7. **Songs are flattened.** `PlanBuilder::buildSong` turns clips into one sorted event list, so the audio thread runs the same code for a pattern and a song. With 500 clips, one edit including the rebuild took about 6 ms.
8. **A loop region turns only at its end.** Playback started after the region runs to the end of the song, then joins the loop.
9. **Export works on a compiled copy**, in the background, so editing can continue.
10. **File format 2** added tracks, clips, markers and the loop region. Version 1 files open with an empty playlist. **Format 3** added the mixer. Older files open with every channel going straight to the master at the saved volume, so they sound the same.
11. **The master is mixer track 0**, so a channel or track without a route needs no special case.
12. **Every connection is an edge** (`EdgeRuntime`) with its own gain ramp and delay line. Channel to track, output, send and sidechain all work the same way.
13. **Things taken away linger.** `MixerBuilder` keeps a removed effect, connection or track in the plan, fading to nothing, and drops it from a later plan. That is what makes edits during playback click-free. A test makes 21 kinds of change during a pure tone and looks for jumps.
14. **Loops cannot be made.** `canRoute` checks outputs, sends and sidechains together. `sanitiseRoutes` applies the same rule to loaded files.
15. **Delay compensation is worked out when a plan is built.** The limiter (64 samples) and plugins have latency. A bypassed effect keeps its latency, so bypassing does not shift timing. Export cuts the total latency off the front.
16. **A solo opens** the track, everything feeding it, and its path to the master.
17. **A sidechain listens** after the source track's effects but before its fader, so a silent track can still trigger ducking. Muting the source stops it.
18. **Scanning happens in another program.** `SonPluginScan` opens one plugin, writes what it found and exits. A crash or a timeout blocks that plugin with the reason. The result is kept in `plugins.xml` next to the settings, and unchanged files are not opened again.
19. **A project names plugins, never files.** Son looks up the plugin's id in its own scanned list, so a project from someone else cannot make it load an arbitrary file.
20. **The running plugin is the truth, the project holds a snapshot.** `PluginHost::sync` pushes a snapshot into the plugin after undo or loading. `collect` writes changes made in the plugin's window back as one undo step, half a second after the user lets go. Plugins also change things by themselves, so a change counts as the user's only after the plugin's window has been opened. A change noticed only on saving is written into every remembered state (`ProjectStore::amend`), so undoing something else does not reset the plugin.
21. **A missing plugin keeps its place, notes and settings.** Its channel is silent, or its slot passes the sound through, until the plugin is back.
22. **Plugins are created, saved and destroyed on the message thread.** Exports get their own copies, so playback is not disturbed.
23. **File format 4** added plugins. Builds from before it refuse such files, because they would lose the plugins on saving.
24. **An audio clip is a view of a file.** `AudioRegion` holds the part to play, gain, fades and direction, all in seconds, and never changes the file. The clip's length in ticks follows from the seconds, and `setTempo` updates it.
25. **Audio is played by position, not by event.** For every segment `AudioTrackRuntime` works out where in the file the song is, so seeking, looping and starting mid-clip need no special case. A cut leaves the difference between what was playing and what plays next, and lets it die away in 2 ms. Where two halves of a cut clip meet, that difference is zero and the cut is inaudible.
26. **Other sample rates** are converted while playing with a 32-tap windowed sinc (error below -70 dB at 1 kHz).
27. **The recorder never waits.** The audio thread copies inputs into a 2.7-second ring buffer, and a thread of its own writes the WAV files. It completes their headers every second, so a crash loses about a second. If the disk falls behind, the gap becomes silence, later audio stays in place, and the status line says how much is missing.
28. **Recordings are moved earlier** by what the device reports for input and output, plus the mixer's own delay, plus Options > Recording offset.
29. **Passes of a loop are takes in one file and one clip.** Choosing a take moves the clip's place in the file, so cutting a clip and choosing a take per piece builds a composite.
30. **Audio inputs open only when a track is armed or monitored**, so Son does not use the microphone until then.
31. **File format 5** added audio clips. Saving copies their files into `Audio/`, and the open project then uses those copies.
32. **Stretching uses Signalsmith Stretch.** Your two candidates were this and Rubber Band. Rubber Band is GPL or a paid license; this one is MIT and header-only, so it adds no condition. The choice rests on the license and on measurements of this library; Rubber Band was not built or compared by ear.
33. **Pitch is shifted by stretching further and resampling.** The library's own pitch shift measured up to 30 cents off on sine waves; this way measured 0. Changes beyond 1.75 times are made in several passes, because the library blurs the sound past 2 times: a click stretched to 300 % spreads over 3 ms instead of 28 ms.
34. **A region's times are as heard.** `stretch`, `semitones` and `sourceBpm` sit next to them, and `setStretch` scales them all, so trimming, splitting and fading need no special cases. `sourceBpm` above 0 means the clip follows the tempo.
35. **`Stretcher` works on two low-priority threads** and keeps results by file, stretch and pitch, plus up to 256 MB of unused ones for undo. Exports take a copy of the project and wait for every stretch, so they never contain the preview.
36. **File format 6** added stretching. Older projects open unchanged.
37. **An automation target is an owner id plus the key that project files already use** (`cutoff`, `send:12`, `plugin:<the plugin's own id>`). Ids are never reused, so a clip whose target is deleted stays, says so and can be pointed at something else. `findTarget` is the one place that turns a target into a name, a range and a value.
38. **Points store the slider's position, 0 to 1, not the value.** A straight line sounds like an even slider movement, also for volume and frequency, and a clip can be moved to another control.
39. **The clip that started last decides.** `automationLanes` turns the clips of a target into stretches that never overlap. After a clip its last value holds; before the first one the control itself decides. That holds after a seek too.
40. **The audio thread writes automated values into its own plan** before each segment. Segments end at clip edges, jumps and loop points, so those are exact to the sample. Volume and pan therefore stay separate in the plan until they are used.
41. **Automation is delayed as much as the sound is** at the place where it acts, so a fader closes on the right note behind an effect that looks ahead.
42. **File format 7** added automation. Older projects open unchanged.
43. **Autosave never touches the project file.** Unsaved work goes to `Recovery/<id>.recovery` next to the settings: one line of JSON about the copy, then the project as it would be saved, with full audio paths. The first change is written at once, later ones at most every 10 seconds. Saving, discarding or undoing everything deletes the copy.
44. **The window only takes a snapshot.** Copying a project shares its data, so a thread of its own can turn it into text and write it. For 5000 clips that is under 1 ms in the window and about 0.3 s in the background.
45. **A lock tells a crash from another running Son.** Each copy has a named system lock, which the system releases however the program ends. Only copies whose lock is free are offered, and nothing is deleted without asking.
46. **A recovered project is unsaved work.** It keeps its old copy until a new one has replaced it, so a second crash loses nothing. It goes back to its own project file when saved, unless that file was saved after the copy was made; then it opens untitled.
47. **A recording's place is written down as soon as it starts**, and again whenever the song jumps. After a crash the WAV file, which is complete to about a second, is put on its track the same way as a finished recording.
48. **Windows inside one window.** `Panel` moves and resizes itself, and `Workspace` keeps each place as a share of its own size, so an arrangement still fits after the main window changes. Real system windows would lose shortcuts and focus to each other.
49. **The browser never reads a disk on the message thread.** Folders are listed when opened, on a small pool, and searches stop as soon as the text changes. Drives are listed without asking whether they are ready, since a sleeping disk takes seconds to answer.
50. **Previews bypass the project.** `Previewer` adds one sound after the engine, so listening is never recorded or exported and needs no plan. It swaps sounds through an atomic pointer and returns the old one through a queue.
51. **Dragged things travel as text** (`Dragged`: "sound:", "pattern:", "plugin:"), so windows need to know nothing about each other.
52. **Sampler treatment is not destructive.** Reverse, normalize, polarity, DC, region, fades and loop are read while playing, from peaks measured once at loading. Only TIME makes a new sound, and only in STRETCH mode. With the defaults, output is identical to before, so older projects (schema 7 and below) sound the same.
53. **The koi are simulated rather than looped, and made of light.** `Pond` keeps a brightness for every character of 6 by 9 pixels. Brightness picks both the character and its colour: thin and cyan, letters and pink, dense and white. The glow is a blur of the same values, and light that lingers leaves a trail. It is drawn 18 times a second, only while the playlist can be seen; a frame takes 1.5 to 5 ms on an i5-4690S depending on the size. The grid above is cached, so clips are not drawn again, and `repaintSeen` leaves out windows in front, so they are not either. Light themes use their own colours on their own background.
54. **Grey steps are offers, not data.** The rack shows a bar of them past the end, and only painting one lengthens the pattern, in the same undo step as the note. A drag that starts inside the pattern stops at its end, so nobody lengthens a pattern by accident. Steps have the same width whatever the length, so nothing jumps when it grows.

55. **Everything is drawn from the koi's material.** `UI/Light` holds the 16 characters, the glow, the meters, the knobs and the line that waves, envelopes and equalizer curves share, so the windows and the pond cannot drift apart. Characters stand for amounts (levels, steps, velocities, sliders); waves are lines, and the mixer's meters solid bars beside a scale in decibels, because they have to be read exactly. The mixer's faders are plain grooves, so that only the meters look like sound. A drawing helper takes its colours from the theme, so every theme gets the same shapes. "Koi" is the first theme.
56. **The equalizer grew from four bands to seven without a new effect.** The new bands start flat, and a flat band is skipped, so older projects sound the same to the last bit; a test compares them. Keys of the old bands did not change, so automation still finds them. **File format 9** marks this: older builds would drop the new bands on saving, so they refuse the file.
57. **A track is only listened to while its equalizer can be seen.** `TrackScope` is a ring of 4096 samples in the track's runtime. The audio thread writes it when asked and never waits; the window reads it 30 times a second. A read can catch a write halfway, which costs one frame of the picture and nothing else.
58. **The picked clip lives in `Session`, as a copy.** Everything that must change or drop it happens there: choosing a pattern, opening another project, moving audio files while saving. It is neither saved nor undone, and it survives deleting the clip it came from.
59. **A sound with a route is a lane of its own.** `Project::sounds` lists every audio file, also without clips. By default clips go where their playlist track goes. Once a sound is routed, its clips leave the lanes of the playlist tracks and play in one that belongs to the sound, so nothing else on those tracks moves with them. Mute and solo of playlist tracks still count. **File format 10** marks this: older builds would drop the routes on saving, so they refuse the file. Older files get their list from their clips.

60. **Saving writes a session, not only a project.** `Sessions/<Name>/<Name>.sonsession` sits next to the settings (on Windows `%APPDATA%\Son\Sessions`), with the audio in `Audio/` beside it. It holds the whole undo and redo history, the selection, the mode, the position, the metronome and count-in, the tracks' inputs, and the windows with their zoom and scroll positions. The first line is plain JSON, so the list opens quickly; the rest is compressed.
61. **A history is written as differences.** Every version of a channel, mixer track, pattern or clip is written once, and a state only names the versions it has. Plugin settings are pooled separately. 500 states of 5000 clips take under 100 KB and one to two seconds to save on an i5-4690S (`"[bench]"`). After loading, the states share their storage again.
62. **Every state of a history is checked like a project file**, by the same `assemble`. All states get the highest `nextId`, so an id that only a redo step knows is not given away.
63. **`.sonproj` stays as the format to pass on.** FILE > "Open project file..." opens one; saving then makes a session and leaves the file as it was. "Export project folder..." writes one without changing what is open.
64. **A sampler note sounds only while it lasts.** One-shot counts for steps in the rack, which have no length of their own (`PlanEvent::step`). Piano roll, keyboard and MIDI notes always end when they end, so older projects can sound shorter there. A channel whose steps become notes follows the same rule.
65. **The sampler's volume sustain marks what carries on after the note.** When the note ends, the level drops to the sustain at most, and the release fades it out. The synth and the other sampler envelopes release from wherever they are.
66. **Sampler envelopes can be off.** The volume then uses `kPlainEnvelope`. **File format 11** marks this and the time modes. In older files the envelopes that did something are switched on.
67. **Effects grow at the end of their tables.** A new setting gets a default that changes nothing, and ranges never change, because files store values by key and automation as a share of the range. Compared sample by sample when this was done, old settings gave the same output in every effect but the reverb, which differs by less than -75 dB (the speed of its movement became a setting). **File format 12** marks the settings, the soft clipper and the distortion rack.
68. **The distortion rack is one effect with fixed settings for each module,** and its order is four more settings. So undo, files and automation need nothing special. A new order or type cannot glide; the sound dips for about 8 ms instead of clicking.
69. **The master of a new project is at 0 dB.** The starter channels are 20% lower instead, so a new project is as loud as before and a full beat does not clip.
70. **Everything about the synth's controls is in one table** (`synthTable`): range, unit, group, and whether it can be modulated. Files, automation, the matrix, the menus and the knobs all read it. Keys never change and ranges never change, for the reasons in 67.
71. **Old synth settings become a preset of the new synth** (`ClassicSynth::upgrade`). The oscillator mix and the LFO depth turned into macros 1 and 2, and the filter envelope's amount is always line 3 of the matrix, because automation of them has to end up somewhere. `moveTarget` converts the curves. **File format 13.**
72. **Wavetables are kept in versions half an octave apart** and each oscillator reads the richest one that stays clean at its pitch and warp. That costs memory (shared by all channels that use the table), not time. 2x oversampling is a choice per sound, for hard warping and drive.
73. **The synth works out modulation every 16 samples** and glides gains, wavetable position and warp in between. Both sides of a voice go through one filter while they are the same. This is what keeps 300 voices within a 128-sample buffer on an i5-4690S.
74. **The synth's effects are the mixer's processors** where those exist, in an order that is part of the sound.
75. **New connections and effects in the mixer wait until they have sound before they fade in,** when they are later than their input. A connection that must go at once because it would make a loop lets its last level die away. Before, both could click, depending on where the wave was.
76. **Oscillator C is an oscillator like the others with a switch to a sample,** not a separate part, so unison, tuning, pan, filter route, modulation and automation are the same for both. The sample's own controls are a group after the oscillators (`syn::smp`).
77. **The FM, AM and RM warps choose one of the two other oscillators.** The first choice is the one that older sounds used (A and B each other). An oscillator is rendered after the one it listens to; in a circle, one hears the block before.
78. **`soundsOf (channel)` lists every sound file that a channel names.** Saving, loading, recovery and moved files go through it, so a new kind of sound only has to be added there.
79. **A plugin preset is the plugin's whole state with its id.** `pluginPresets` refuses the settings of another plugin, because a plugin may do anything with data it does not know. Loading one is an ordinary edit of the project's snapshot (see 20), so undo needs nothing special. The preset's name is saved with the plugin in the project; older builds ignore it, so the file format stays the same.
80. **An effect preset is the effect as project files describe it,** without its id, bypass, sidechain or plugin. So a setting that is added later is saved by itself, and older presets get its default. `effectPresetFiles::menu` serves the equalizer and all other effects.
81. **The icon is a koi of the pond.** `scripts/make_icon.py` repeats the shapes, marks, characters and colours of `Pond.cpp`, so a change there has to be made in both. Sizes up to 48 pixels use `SonSmall.png`, where the koi is smooth, because characters cannot be read there.
82. **The installer works for one user, without an administrator.** The C++ runtime is linked into the programs, so nothing else has to be installed. Removing Son leaves the user's sessions, presets and settings. The installer is not signed, so Windows can warn about it.

### Planned types

- `Clip` (patterns, audio and automation today) gains a MIDI variant.

## Dependencies and licenses

Son: Copyright (C) 2026 leroyray. It is free software under the GNU Affero General Public License, version 3; the text is in `LICENSE`. It comes without any warranty. The source is at https://github.com/leroyray/Son. Whoever passes Son on, changed or not, has to offer its source under the same license. The parts below keep their own licenses.

| Dependency | Version | License | What it means if you distribute Son |
|---|---|---|---|
| JUCE | 8.0.18-security, `e929d107` | AGPLv3 **or** commercial JUCE 8 license | Publish Son's source under AGPLv3, or hold a JUCE license. Check JUCE's current terms and tiers. |
| Signalsmith Stretch | 1.4.0, `a670068d` | MIT | Include its copyright notice and license text with Son |
| Signalsmith Linear (used by Stretch) | 0.6.6, `7bb1c8f3` | MIT | Include its copyright notice and license text with Son |
| Catch2 | 3.16.1, `08092139` | BSL-1.0 | Tests only, not shipped |
| JetBrains Mono | 2.304 | SIL OFL 1.1 | May be bundled. Keep `OFL.txt` with it and don't sell the font alone. |
| ASIO SDK header (optional, in JUCE) | bundled | Steinberg license or GPLv3 | Off by default. Closed-source use needs Steinberg's signed agreement. |
| VST3 SDK (in JUCE) | bundled | MIT | Include its copyright notice. Using the VST name or logo has rules of its own, in the PDF next to the SDK. |

