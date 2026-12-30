add_executable(son_tests ModelTests.cpp EngineTests.cpp ProjectFileTests.cpp PlaylistTests.cpp MixerTests.cpp UiTests.cpp PluginTests.cpp AudioClipTests.cpp AutomationTests.cpp RecoveryTests.cpp SessionTests.cpp SamplerTests.cpp SynthTests.cpp WindowTests.cpp)
target_link_libraries(son_tests PRIVATE son_ui son_warnings Catch2::Catch2WithMain)
list(APPEND CMAKE_MODULE_PATH ${Catch2_SOURCE_DIR}/extras)
include(Catch)
catch_discover_tests(son_tests DISCOVERY_MODE PRE_TEST)

target_compile_definitions(son_tests PRIVATE SON_EXAMPLES="${PROJECT_SOURCE_DIR}/Examples")

# Plugins for the host tests, all in one folder: one that works, one that crashes and one that hangs.
set(SON_TEST_PLUGINS ${CMAKE_CURRENT_BINARY_DIR}/plugins)
juce_add_plugin(SonTest PRODUCT_NAME "Son Test" COMPANY_NAME "Son" PLUGIN_MANUFACTURER_CODE Sonn PLUGIN_CODE Tst1
    FORMATS VST3 IS_SYNTH TRUE NEEDS_MIDI_INPUT TRUE VST3_AUTO_MANIFEST FALSE COPY_PLUGIN_AFTER_BUILD FALSE)
target_sources(SonTest PRIVATE Plugins/TestPlugin.cpp)
target_compile_definitions(SonTest PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(SonTest PRIVATE juce::juce_audio_processors PUBLIC juce::juce_recommended_config_flags)
add_custom_command(TARGET SonTest_VST3 POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory "$<TARGET_GENEX_EVAL:SonTest_VST3,$<TARGET_PROPERTY:SonTest_VST3,JUCE_PLUGIN_ARTEFACT_FILE>>" "${SON_TEST_PLUGINS}/good/Son Test.vst3")
foreach(kind Crash Hang)
    add_library(Son${kind} MODULE Plugins/BadPlugin.cpp)
    set_target_properties(Son${kind} PROPERTIES PREFIX "" SUFFIX ".vst3" OUTPUT_NAME ${kind} LIBRARY_OUTPUT_DIRECTORY ${SON_TEST_PLUGINS}/bad)
endforeach()
target_compile_definitions(SonHang PRIVATE SON_HANG=1)
add_dependencies(son_tests SonTest_VST3 SonCrash SonHang SonPluginScan)
target_compile_definitions(son_tests PRIVATE SON_TEST_PLUGINS="${SON_TEST_PLUGINS}" SON_SCANNER="$<TARGET_FILE:SonPluginScan>")
