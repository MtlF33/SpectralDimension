cmake_minimum_required(VERSION 3.22)

# macOS: one "universal" plugin for Apple Silicon and Intel Macs, macOS 11+ (ignored on Windows).
set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "")
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")

project(SpectralDimension VERSION 1.0.0)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Static C++ runtime: works on any Windows PC without the Visual C++ redistributable.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

add_subdirectory(JUCE)

set(SD_FORMATS VST3 Standalone)
if (APPLE)
    list(APPEND SD_FORMATS AU)
endif()

# Identity: hosts find the plugin in saved projects by these codes. Never change them.
juce_add_plugin(SpectralDimension
    COMPANY_NAME "33Audio"
    PRODUCT_NAME "Spectral Dimension"
    BUNDLE_ID "com.33audio.spectraldimension"
    PLUGIN_MANUFACTURER_CODE Ttau
    PLUGIN_CODE Tsdm
    FORMATS ${SD_FORMATS}
    IS_SYNTH FALSE
    NEEDS_MIDI_INPUT FALSE
    NEEDS_MIDI_OUTPUT FALSE
    IS_MIDI_EFFECT FALSE
    EDITOR_WANTS_KEYBOARD_FOCUS FALSE
    VST3_CATEGORIES Fx Reverb
    AU_MAIN_TYPE kAudioUnitType_Effect
    COPY_PLUGIN_AFTER_BUILD FALSE)

target_sources(SpectralDimension
    PRIVATE
        Source/PluginProcessor.cpp
        Source/PluginEditor.cpp
        Source/PresetManager.cpp
        Source/LookAndFeel.cpp
        Source/Visualiser.cpp
        Source/Parameters.h
        Source/dsp/DspCore.h
        Source/dsp/ReverbEngine.h
        Source/dsp/Creative.h
        Source/dsp/ModulationEngine.h
        Source/dsp/SpectralProcessor.h)

target_compile_definitions(SpectralDimension
    PUBLIC
        JUCE_WEB_BROWSER=0
        JUCE_USE_CURL=0
        JUCE_VST3_CAN_REPLACE_VST2=0
        JUCE_DISPLAY_SPLASH_SCREEN=0)

target_link_libraries(SpectralDimension
    PRIVATE
        juce::juce_audio_utils
        juce::juce_dsp
    PUBLIC
        juce::juce_recommended_config_flags
        juce::juce_recommended_lto_flags
        juce::juce_recommended_warning_flags)

# Offline checks: build\Release\SpectralDimensionTests.exe (PASS / FAIL).
add_executable(SpectralDimensionTests Tests/Tests.cpp)
target_link_libraries(SpectralDimensionTests PRIVATE SpectralDimension)
target_include_directories(SpectralDimensionTests PRIVATE $<TARGET_PROPERTY:SpectralDimension,INCLUDE_DIRECTORIES>)
target_compile_definitions(SpectralDimensionTests PRIVATE $<TARGET_PROPERTY:SpectralDimension,COMPILE_DEFINITIONS>)

# Phase 5 stress tests (allocation counter, threads, host edge cases, CPU): build\Release\SpectralDimensionStress.exe
add_executable(SpectralDimensionStress Tests/Stress.cpp)
target_link_libraries(SpectralDimensionStress PRIVATE SpectralDimension)
target_include_directories(SpectralDimensionStress PRIVATE $<TARGET_PROPERTY:SpectralDimension,INCLUDE_DIRECTORIES>)
target_compile_definitions(SpectralDimensionStress PRIVATE $<TARGET_PROPERTY:SpectralDimension,COMPILE_DEFINITIONS>)

# Minimal VST3 host: checks that the built bundle loads like it would in FL Studio.
juce_add_console_app(SpectralDimensionScan PRODUCT_NAME "SpectralDimensionScan")
target_sources(SpectralDimensionScan PRIVATE Tests/ScanVst3.cpp)
target_compile_definitions(SpectralDimensionScan PRIVATE
    JUCE_PLUGINHOST_VST3=1
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0)
target_link_libraries(SpectralDimensionScan PRIVATE
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_recommended_config_flags)
