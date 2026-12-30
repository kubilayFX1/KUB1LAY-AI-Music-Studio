cmake_minimum_required(VERSION 3.22)
project(KUB1LAY_AI_Music_Studio VERSION 0.2.0 LANGUAGES C CXX)
set(CMAKE_CXX_STANDARD 17)
include(FetchContent)
FetchContent_Declare(JUCE GIT_REPOSITORY https://github.com/juce-framework/JUCE GIT_TAG 8.0.4 GIT_SHALLOW TRUE)
FetchContent_MakeAvailable(JUCE)

set(DEFS JUCE_WEB_BROWSER=0 JUCE_USE_CURL=0 JUCE_VST3_CAN_REPLACE_VST2=0 JUCE_USE_MP3AUDIOFORMAT=1)

# FL Studio companion instrument.
juce_add_plugin(Studio
  PRODUCT_NAME "KUB1LAY AI Music Studio"
  COMPANY_NAME "KUB1LAY"
  PLUGIN_MANUFACTURER_CODE Kb1l
  PLUGIN_CODE Kams
  FORMATS VST3
  IS_SYNTH TRUE
  NEEDS_MIDI_INPUT TRUE
  VST3_CATEGORIES Instrument Synth)
target_sources(Studio PRIVATE Source/Plugin.cpp Source/Audio/RealtimeSampleEngine.cpp Source/Core/ProjectModel.cpp Source/Core/ProjectJson.cpp Source/IO/MidiFileIO.cpp)
target_compile_definitions(Studio PUBLIC ${DEFS})
target_link_libraries(Studio PRIVATE juce::juce_audio_utils PUBLIC juce::juce_recommended_config_flags)

# Primary standalone desktop workspace.
juce_add_gui_app(StudioDesktop
  PRODUCT_NAME "KUB1LAY AI Music Studio"
  COMPANY_NAME "KUB1LAY"
  VERSION "0.2.0")
target_sources(StudioDesktop PRIVATE Source/App/Main.cpp Source/Analysis/AudioAnalysis.cpp Source/Audio/AudioEngine.cpp Source/Audio/AudioPlaybackBuffer.cpp Source/Audio/SampleLibrary.cpp Source/Audio/SamplePlayer.cpp Source/Core/ProjectModel.cpp Source/Core/ProjectJson.cpp Source/IO/MidiFileIO.cpp Source/IO/WavFileIO.cpp Source/IO/AudioFileIO.cpp Source/IO/ProjectAssetIO.cpp)
target_compile_definitions(StudioDesktop PRIVATE ${DEFS})
target_link_libraries(StudioDesktop PRIVATE juce::juce_gui_extra juce::juce_audio_utils juce::juce_audio_basics juce::juce_audio_formats juce::juce_cryptography juce::juce_recommended_config_flags)

# Regression tests.
juce_add_console_app(EngineTest)
target_sources(EngineTest PRIVATE Tests/EngineTest.cpp Source/Plugin.cpp Source/Audio/RealtimeSampleEngine.cpp)
target_compile_definitions(EngineTest PRIVATE ${DEFS} JucePlugin_Name="Test")
target_link_libraries(EngineTest PRIVATE juce::juce_audio_utils)

add_executable(CoreModelTest)
target_sources(CoreModelTest PRIVATE Tests/CoreModelTest.cpp Source/Analysis/AudioAnalysis.cpp Source/Audio/AudioPlaybackBuffer.cpp Source/Audio/AudioEngine.cpp Source/Audio/SampleLibrary.cpp Source/Audio/SamplePlayer.cpp Source/Core/ProjectModel.cpp Source/Core/ProjectJson.cpp Source/IO/MidiFileIO.cpp Source/IO/WavFileIO.cpp Source/IO/AudioFileIO.cpp Source/IO/ProjectAssetIO.cpp)
target_compile_features(CoreModelTest PRIVATE cxx_std_17)
target_compile_definitions(CoreModelTest PRIVATE ${DEFS})
target_link_libraries(CoreModelTest PRIVATE juce::juce_core juce::juce_audio_basics juce::juce_audio_formats juce::juce_cryptography)

enable_testing()
add_test(NAME engine COMMAND EngineTest)
add_test(NAME core_model COMMAND CoreModelTest)
