cmake_minimum_required(VERSION 3.22)
project(SpotifyAB VERSION 0.6.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(JUCE_PATH "/Applications/JUCE" CACHE PATH "Path to the JUCE source tree")
add_subdirectory("${JUCE_PATH}" "${CMAKE_BINARY_DIR}/JUCE")
add_library(referencecheck_ebur128 STATIC ThirdParty/libebur128/ebur128.c)
target_include_directories(referencecheck_ebur128 PUBLIC ThirdParty/libebur128)
set_target_properties(referencecheck_ebur128 PROPERTIES POSITION_INDEPENDENT_CODE ON C_VISIBILITY_PRESET hidden)
juce_add_plugin(SpotifyAB
    COMPANY_NAME "DG Audio"
    BUNDLE_ID "com.dgaudio.spotifyab"
    PLUGIN_MANUFACTURER_CODE DgAu
    PLUGIN_CODE SpAb
    FORMATS AU Standalone
    PRODUCT_NAME "Reference Check"
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS TRUE
    COPY_PLUGIN_AFTER_BUILD FALSE)
target_sources(SpotifyAB PRIVATE Source/PluginProcessor.cpp Source/PluginProcessor.h Source/PluginEditor.cpp Source/PluginEditor.h Source/SpotifyClient.cpp Source/SpotifyClient.h Source/SpotifyCredentials.mm Source/ListeningBands.h Source/SpectrumAnalyzer.cpp Source/SpectrumAnalyzer.h Source/Metering.cpp Source/Metering.h Source/SpotifyAudioInput.cpp Source/SpotifyAudioInput.h Source/CaptureProtocol.h Source/ReferenceComparison.cpp Source/ReferenceComparison.h Source/SpotifySearch.cpp Source/SpotifySearch.h)
target_compile_definitions(SpotifyAB PUBLIC JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0)
target_link_libraries(SpotifyAB PRIVATE referencecheck_ebur128 juce::juce_audio_utils juce::juce_cryptography juce::juce_dsp "-framework Security" PUBLIC juce::juce_recommended_config_flags juce::juce_recommended_warning_flags)

option(SPOTIFYAB_BUILD_TESTS "Build audio processing checks" OFF)
if(SPOTIFYAB_BUILD_TESTS)
    enable_testing()
    add_executable(SpotifyABTests)
    target_sources(SpotifyABTests PRIVATE Tests/AudioTests.cpp)
    target_include_directories(SpotifyABTests PRIVATE Source)
    target_link_libraries(SpotifyABTests PRIVATE SpotifyAB referencecheck_ebur128 juce::juce_audio_utils juce::juce_cryptography juce::juce_dsp)
    add_test(NAME audio_processing COMMAND SpotifyABTests)
endif()

foreach(formatTarget SpotifyAB_AU SpotifyAB_Standalone)
    add_custom_command(TARGET ${formatTarget} POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_BUNDLE_DIR:${formatTarget}>/Contents/Resources"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_CURRENT_SOURCE_DIR}/ThirdParty/libebur128/COPYING" "$<TARGET_BUNDLE_DIR:${formatTarget}>/Contents/Resources/libebur128-LICENSE.txt"
        COMMAND /usr/bin/codesign --force --sign - "$<TARGET_BUNDLE_DIR:${formatTarget}>"
        VERBATIM)
endforeach()

juce_add_gui_app(ReferenceCheckCapture
    COMPANY_NAME "DG Audio"
    BUNDLE_ID "com.dgaudio.referencecheck.capture"
    PRODUCT_NAME "Reference Check Capture"
    PLIST_TO_MERGE "<plist><dict><key>LSUIElement</key><true/><key>NSAudioCaptureUsageDescription</key><string>Route Spotify audio into Reference Check so you can compare, filter, and meter it in Logic.</string></dict></plist>")
set_target_properties(ReferenceCheckCapture PROPERTIES OSX_DEPLOYMENT_TARGET "14.2")
target_sources(ReferenceCheckCapture PRIVATE CaptureApp/Main.mm Source/CaptureProtocol.h)
target_include_directories(ReferenceCheckCapture PRIVATE Source)
target_compile_definitions(ReferenceCheckCapture PRIVATE JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 REFERENCE_CHECK_CAPTURE_VERSION="${PROJECT_VERSION}")
target_link_libraries(ReferenceCheckCapture PRIVATE juce::juce_gui_basics "-framework CoreAudio")
add_custom_command(TARGET ReferenceCheckCapture POST_BUILD COMMAND /usr/bin/codesign --force --sign - "$<TARGET_BUNDLE_DIR:ReferenceCheckCapture>" VERBATIM)
