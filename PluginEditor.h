#pragma once

#include <JuceHeader.h>
#include <array>
#include <bitset>
#include <functional>

#include "PluginProcessor.h"

//==============================================================================
/** One chord pad. Mouse down sounds the chord (via the processor's GUI
    event queue), mouse up releases it. Right-click or double-click asks
    for the pad editor. The lit state is driven from the processor, so
    MIDI-triggered presses light up too. */
class PadComponent : public juce::Component
{
public:
    PadComponent();

    void setChordName(const juce::String& name);
    void setTriggerNoteName(const juce::String& name);
    void setRimColour(juce::Colour colour);
    void setActive(bool shouldBeActive);

    std::function<void()> onPress;
    std::function<void()> onRelease;
    std::function<void()> onEditRequest;

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;
    void mouseDoubleClick(const juce::MouseEvent&) override;

private:
    juce::String chordName, triggerName;
    juce::Colour rim { juce::Colours::grey };
    bool active = false;
    bool mouseHeld = false;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PadComponent)
};

//==============================================================================
/** Small piano keyboard (MIDI 36-83, C2-B5). Two highlight sources:
    notes the pads are outputting (magenta) and notes held on the
    user's own MIDI keyboard (cyan). Output wins when both apply. */
class KeyboardComponent : public juce::Component
{
public:
    KeyboardComponent();

    void setNoteStates(const std::bitset<128>& inputNotes,
                       const std::bitset<128>& outputNotes);

    void paint(juce::Graphics&) override;

    static constexpr int lowNote = 36;   // C2
    static constexpr int highNote = 83;  // B5

private:
    juce::Rectangle<float> getKeyRect(int midiNote) const;
    static bool isBlackKey(int midiNote);

    std::bitset<128> inputState, outputState;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(KeyboardComponent)
};

//==============================================================================
/** Pad editor overlay: root / type / octave / on-bass for one pad.
    Changes apply to the processor immediately. */
class PadEditorPanel : public juce::Component
{
public:
    explicit PadEditorPanel(ChordPadVSTAudioProcessor&);

    void openForPad(int padIndex);
    void close();

    std::function<void()> onPadChanged;

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    void applyFromControls();
    void loadFromPad();

    ChordPadVSTAudioProcessor& audioProcessor;
    int currentPad = 0;

    juce::Label titleLabel;
    juce::Label rootLabel, typeLabel, octaveLabel, onBassLabel;
    juce::ComboBox rootBox, typeBox, octaveBox, onBassBox;
    juce::TextButton doneButton { "Done" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PadEditorPanel)
};

//==============================================================================
class ChordPadVSTAudioProcessorEditor : public juce::AudioProcessorEditor,
                                        private juce::Timer
{
public:
    explicit ChordPadVSTAudioProcessorEditor(ChordPadVSTAudioProcessor&);
    ~ChordPadVSTAudioProcessorEditor() override;

    void paint(juce::Graphics&) override;
    void resized() override;

private:
    void timerCallback() override;
    void refreshPadLabels();
    void applyKeyAssignFromControls();

    ChordPadVSTAudioProcessor& audioProcessor;

    juce::Label titleLabel, subTitleLabel;
    juce::Label detectedCaption, detectedLabel;
    juce::Label keyCaption;
    juce::ComboBox keyRootBox, keyModeBox;
    juce::ToggleButton jazzToggle { "Jazz" };
    juce::ToggleButton rootlessToggle { "Rootless" };
    juce::ToggleButton bassToggle { "Bass" };
    juce::Label triggerHintLabel;
    juce::Label bankALabel, bankBLabel;
    juce::Label footerLabel;

    std::array<PadComponent, ChordPadVSTAudioProcessor::numPads> pads;
    KeyboardComponent keyboard;
    PadEditorPanel padEditor;

    juce::String lastDetectedName;
    std::bitset<128> lastInputState, lastOutputState;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ChordPadVSTAudioProcessorEditor)
};
