add_library(son_core STATIC
    Automation/Automation.cpp
    Audio/Engine.cpp Audio/Previewer.cpp Audio/SampleLibrary.cpp Audio/Stretcher.cpp
    Export/OfflineRenderer.cpp
    Instruments/ChannelRuntime.cpp Instruments/DrumKit.cpp Instruments/SynthEffects.cpp Instruments/SynthEngine.cpp Instruments/SynthModel.cpp Instruments/Wavetables.cpp
    Mixer/EffectInfo.cpp Mixer/Effects.cpp Mixer/MixerGraph.cpp Mixer/MixerOps.cpp
    Plugins/PluginCatalog.cpp Plugins/PluginHost.cpp Plugins/PluginInstance.cpp Plugins/PluginPresets.cpp
    PianoRoll/NoteOps.cpp Playlist/ClipOps.cpp
    Project/Model.cpp Project/ProjectFile.cpp Project/ProjectStore.cpp Project/Recovery.cpp Project/SessionFile.cpp
    Audio/AudioRecorder.cpp Sequencer/AudioClips.cpp Sequencer/RenderPlan.cpp)
target_link_libraries(son_core PUBLIC son_juce PRIVATE son_warnings signalsmith-stretch)
target_include_directories(son_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})

juce_add_binary_data(son_assets HEADER_NAME SonAssets.h NAMESPACE SonAssets
    SOURCES ${CMAKE_SOURCE_DIR}/Resources/Fonts/JetBrainsMono-Regular.ttf)

add_library(son_ui STATIC
    Application/Session.cpp Automation/CurveEditor.cpp Mixer/EffectPanel.cpp Mixer/EffectPresets.cpp Mixer/EqualizerPanel.cpp Mixer/MixerPanel.cpp PianoRoll/PianoRollPanel.cpp Playlist/PlaylistPanel.cpp
    Plugins/PluginBrowser.cpp Plugins/PluginWindows.cpp
    UI/Bars.cpp UI/BrowserPanel.cpp UI/Controls.cpp UI/Icons.cpp UI/InstrumentPanel.cpp UI/Light.cpp UI/MainComponent.cpp UI/Panel.cpp UI/Pond.cpp UI/RackPanel.cpp UI/RecoveryList.cpp UI/SessionList.cpp UI/SidePanels.cpp UI/SynthDisplays.cpp UI/SynthView.cpp UI/Theme.cpp UI/WaveEditor.cpp
    Utilities/Platform.cpp)
target_link_libraries(son_ui PUBLIC son_core PRIVATE son_assets son_warnings)

juce_add_gui_app(Son PRODUCT_NAME "Son" COMPANY_NAME "Son" BUNDLE_ID "org.son.daw"
    ICON_BIG ${CMAKE_SOURCE_DIR}/Resources/Icon/Son.png ICON_SMALL ${CMAKE_SOURCE_DIR}/Resources/Icon/SonSmall.png
    MICROPHONE_PERMISSION_ENABLED TRUE MICROPHONE_PERMISSION_TEXT "Son records from the microphone or audio interface when you arm a track.")
target_sources(Son PRIVATE Application/Main.cpp)
target_link_libraries(Son PRIVATE son_ui son_warnings)

# Looks inside plugin files for the app, in a process of its own. It has to sit next to the app.
add_executable(SonPluginScan Scanner/Main.cpp)
target_link_libraries(SonPluginScan PRIVATE son_juce son_warnings)
add_dependencies(Son SonPluginScan)
add_custom_command(TARGET Son POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_FILE:SonPluginScan> $<TARGET_FILE_DIR:Son>)
