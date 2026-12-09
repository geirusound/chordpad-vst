cmake_minimum_required(VERSION 3.22)

project(ChordPadVST VERSION 0.1.0)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ---------------------------------------------------------------------------
# JUCE (fetched automatically; the VST3 SDK bundled with JUCE is used)
# ---------------------------------------------------------------------------
include(FetchContent)

FetchContent_Declare(
    JUCE
    GIT_REPOSITORY https://github.com/juce-framework/JUCE.git
    GIT_TAG        8.0.4
    GIT_SHALLOW    TRUE
)

FetchContent_MakeAvailable(JUCE)

# ---------------------------------------------------------------------------
# Plugin target — a MIDI chord generator: it produces no audio of its
# own, it outputs chord MIDI notes for the host to route onward
# (Scaler-style). Built as a synth (not a VST3 MIDI effect, which hosts
# such as FL Studio handle poorly) with MIDI in + MIDI out.
# ---------------------------------------------------------------------------
juce_add_plugin(ChordPadVST
    COMPANY_NAME            "GaleMuse"
    PLUGIN_MANUFACTURER_CODE Gamu
    PLUGIN_CODE             ChPd
    FORMATS                 VST3 Standalone
    PRODUCT_NAME            "ChordPad"
    IS_SYNTH                  TRUE
    NEEDS_MIDI_INPUT          TRUE
    NEEDS_MIDI_OUTPUT         TRUE
    IS_MIDI_EFFECT            FALSE
    COPY_PLUGIN_AFTER_BUILD   FALSE
    VST3_CATEGORIES           "Instrument"
)

juce_generate_juce_header(ChordPadVST)

target_sources(ChordPadVST PRIVATE
    PluginProcessor.cpp
    PluginEditor.cpp
    ChordTheory.cpp
)

target_compile_definitions(ChordPadVST PRIVATE
    JUCE_WEB_BROWSER=0
    JUCE_USE_CURL=0
    JUCE_VST3_CAN_REPLACE_VST2=0
)

target_link_libraries(ChordPadVST PRIVATE
    juce::juce_audio_basics
    juce::juce_audio_processors
    juce::juce_audio_utils
    juce::juce_gui_basics
    juce::juce_gui_extra
    juce::juce_recommended_config_flags
    juce::juce_recommended_warning_flags
)
