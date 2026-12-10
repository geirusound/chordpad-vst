#pragma once

#include <JuceHeader.h>
#include <array>
#include <bitset>
#include <functional>
#include <memory>

#include "PluginProcessor.h"

//==============================================================================
/** One chord pad. In play mode (the default) a left-button press
    sounds the chord (via the processor's GUI event queue) and
    releasing it stops the chord — left-button double-clicks simply
    re-articulate it and never open the editor. A right-click asks
    for the pad editor in either mode and sends no MIDI. Dragging a
    held pad past a small threshold (play mode only) asks the editor
    to start an external drag of the chord as a .mid file; the press
    is released first so nothing is left sounding. In EDIT mode a
    left click asks for the pad editor instead and sends no MIDI, and
    no drag starts. The lit state is driven from the processor, so
    MIDI-triggered presses light up too. */
class PadComponent : public juce::Component,
                     private juce::Timer
{
public:
    PadComponent();

    void setChordName(const juce::String& name);
    void setTriggerNoteName(const juce::String& name);
    void setRimColour(juce::Colour colour);
    void setActive(bool shouldBeActive);
    void setEditMode(bool shouldBeEditMode);

    std::function<void()> onPress;
    std::function<void()> onRelease;
    std::function<void()> onEditRequest;
    std::function<void()> onDragRequested;

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;

private:
    void timerCallback() override;

    juce::String chordName, triggerName;
    juce::Colour rim { juce::Colours::grey };
    bool active = false;
    bool mouseHeld = false;
    bool editMode = false;
    bool dragStarted = false;
    float releaseFade = 0.0f;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(PadComponent)
};

//==============================================================================
/** Small piano keyboard (MIDI 36-83, C2-B5). Two highlight sources:
    notes the pads are outputting (magenta) and notes the user is
    playing (cyan). Output wins when both apply. The keyboard is also
    playable with the mouse: press a key to send that note, drag
    across keys to glissando, release to stop. */
class KeyboardComponent : public juce::Component
{
public:
    KeyboardComponent();
    ~KeyboardComponent() override;

    void setNoteStates(const std::bitset<128>& inputNotes,
                       const std::bitset<128>& outputNotes);

    std::function<void(int)> onNoteOn;
    std::function<void(int)> onNoteOff;

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;

    static constexpr int lowNote = 36;   // C2
    static constexpr int highNote = 83;  // B5

private:
    juce::Rectangle<float> getKeyRect(int midiNote) const;
    int getNoteAtPosition(float x, float y) const;
    void releaseMouseNote();
    static bool isBlackKey(int midiNote);

    std::bitset<128> inputState, outputState;
    int mouseNote = -1;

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
    void refreshSegmentedControls();
    void applyKeyAssignFromControls();
    void startPadDrag(int index);
    int dragLengthTicks() const;

    ChordPadVSTAudioProcessor& audioProcessor;
    std::unique_ptr<juce::LookAndFeel> lookAndFeel;

    juce::Label titleLabel, subTitleLabel;
    juce::Label detectedCaption, detectedLabel;
    juce::Label keyCaption;
    juce::ComboBox keyRootBox;
    std::array<juce::TextButton, 2> keyModeButtons;
    int keyModeIndex = 0; // 0 = Major, 1 = Minor
    juce::ToggleButton jazzToggle { "Jazz" };
    juce::ToggleButton rootlessToggle { "Rootless" };
    juce::ToggleButton bassToggle { "Bass" };
    juce::TextButton editButton { "EDIT" };
    juce::ToggleButton thruToggle { "THRU" };
    juce::ToggleButton arpToggle { "ARP" };
    juce::ComboBox arpPatternBox, arpRateBox, arpGateBox;
    std::array<juce::TextButton, 2> arpOctaveButtons;
    juce::Label dragLengthLabel;
    std::array<juce::TextButton, 3> dragLengthButtons;
    int dragLengthIndex = 2; // 0 = 1 beat, 1 = 2 beats, 2 = 1 bar
    bool editMode = false;
    juce::Label bankALabel, bankBLabel;
    juce::Label footerLabel;

    std::array<PadComponent, ChordPadVSTAudioProcessor::numPads> pads;
    KeyboardComponent keyboard;
    PadEditorPanel padEditor;

    juce::String lastDetectedName;
    std::bitset<128> lastInputState, lastOutputState;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ChordPadVSTAudioProcessorEditor)
};
