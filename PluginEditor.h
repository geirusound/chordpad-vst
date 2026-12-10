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
/** SEQ slot strip: the progression slots (4 or 8, one beat each)
    plus a labelled DRAG MIDI handle. A plain click on a filled slot
    removes it (decided on mouse-up); dragging a filled slot
    sideways reorders the progression in place — the grabbed slot
    follows the mouse, the others shift to preview the new order,
    and dropping commits (dropping outside the strip cancels).
    Dragging the DRAG MIDI handle past a small threshold asks the
    editor to start an external drag of the whole progression as
    one .mid file. The cursor slot (next to fill) gets a bright
    border; the slot the preview is sounding gets the magenta
    output tint. */
class SeqStripComponent : public juce::Component
{
public:
    SeqStripComponent();

    void setState(const std::array<ChordPadVSTAudioProcessor::SeqSlot,
                                   ChordPadVSTAudioProcessor::maxSeqSlots>& slots,
                  int slotCount, int cursor, int currentSlot);

    std::function<void(int)> onSlotClicked;
    std::function<void(int, int)> onSlotMoved;
    std::function<void()> onDragRequested;

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseUp(const juce::MouseEvent&) override;
    void mouseMove(const juce::MouseEvent&) override;
    void mouseExit(const juce::MouseEvent&) override;

    /** Slot area / drag-handle area, in local coordinates. The top
        row of the strip is left for the editor's SEQ controls. */
    juce::Rectangle<int> getSlotsArea() const;
    juce::Rectangle<int> getDragHandleArea() const;
    juce::Rectangle<int> getSlotRect(int index) const;

private:
    std::array<ChordPadVSTAudioProcessor::SeqSlot,
               ChordPadVSTAudioProcessor::maxSeqSlots> slots;
    int slotCount = 4;
    int cursor = 0;
    int currentSlot = -1;
    bool dragArmed = false;
    bool dragStarted = false;
    /** Filled slot pressed and not yet released: removed on mouse-up
        only if the press stayed a plain click; dragging it sideways
        past the threshold turns the press into a reorder instead. */
    int pressedSlot = -1;
    bool reordering = false;
    int dragTargetIndex = -1; // where the grabbed slot would land
    int dragMouseX = 0;
    int grabOffsetX = 0;      // mouse x within the grabbed slot

    bool anySlotFilled() const;
    int filledCount() const;
    int targetIndexForX(int mouseX) const;
    void updateCursor(juce::Point<int> position);

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(SeqStripComponent)
};

//==============================================================================
/** Flat rotary knob with caption + readout, in the same matte design
    language as the chips: dark disc, hairline border, thin value arc
    and indicator line, no gloss. Drag vertically (Shift = fine) or
    use the mouse wheel. Value is normalised 0-1; the editor maps it
    to rate divisions / FREE beats / gate percent. */
class KnobComponent : public juce::Component
{
public:
    KnobComponent();

    void setCaption(const juce::String& text);
    void setValueText(const juce::String& text);
    void setNormalized(double value);
    double getNormalized() const { return normalized; }

    std::function<void(double)> onValueChanged;

    void paint(juce::Graphics&) override;
    void mouseDown(const juce::MouseEvent&) override;
    void mouseDrag(const juce::MouseEvent&) override;
    void mouseWheelMove(const juce::MouseEvent&,
                        const juce::MouseWheelDetails&) override;

private:
    void setNormalizedFromUser(double value);

    juce::String caption, valueText;
    double normalized = 0.5;
    double dragStartNormalized = 0.5;
    int dragStartY = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(KnobComponent)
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
    void startSeqDrag();
    void refreshSeqStrip();
    void refreshKnobs();
    void setSeqMode(bool shouldBeOn);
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
    juce::ToggleButton trigToggle { "TRIG" };
    juce::ToggleButton seqToggle { "SEQ" };
    juce::Label seqCaption;
    juce::TextButton seqPlayButton { "PLAY" };
    std::array<juce::TextButton, 2> seqCountButtons;
    juce::TextButton seqClearButton { "CLEAR" };
    SeqStripComponent seqStrip;
    bool seqMode = false;
    int lastSeqVersion = -1;
    int lastSeqCurrentSlot = -2;
    juce::ToggleButton arpToggle { "ARP" };
    juce::ComboBox arpPatternBox;
    KnobComponent arpRateKnob, arpGateKnob, velKnob;
    juce::ToggleButton arpFreeToggle { "FREE" };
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

    juce::String lastDisplayName;
    bool lastDisplayActive = false;
    std::bitset<128> lastInputState, lastOutputState;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ChordPadVSTAudioProcessorEditor)
};
