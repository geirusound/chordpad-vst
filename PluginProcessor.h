#pragma once

#include <JuceHeader.h>
#include <array>
#include <bitset>
#include <vector>

#include "ChordTheory.h"

//==============================================================================
/** ChordPad VST — a MIDI chord generator.

    The pads hold chords (ported 1:1 from the iOS ChordPad). Pressing a
    pad — with the mouse, or via an incoming MIDI note in the trigger
    range C1-D#2 (24-39) — sends the chord's notes to the plugin's MIDI
    output for the host to route to another channel/instrument.
    All other incoming notes are analysed by the chord detector, whose
    result the editor shows in its big readout.

    The processor produces no audio; the stereo output bus stays silent.
*/
class ChordPadVSTAudioProcessor : public juce::AudioProcessor
{
public:
    ChordPadVSTAudioProcessor();
    ~ChordPadVSTAudioProcessor() override;

    //==========================================================================
    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;

    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    //==========================================================================
    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    //==========================================================================
    const juce::String getName() const override { return JucePlugin_Name; }

    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    //==========================================================================
    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram(int) override {}
    const juce::String getProgramName(int) override { return {}; }
    void changeProgramName(int, const juce::String&) override {}

    //==========================================================================
    // State persistence is out of scope for v0.1 (see spec.md).
    void getStateInformation(juce::MemoryBlock&) override {}
    void setStateInformation(const void*, int) override {}

    //==========================================================================
    // Editor-facing API (message thread).
    static constexpr int numPads = 16;
    static constexpr int triggerLowNote = 24;   // C1
    static constexpr int triggerHighNote = 39;  // D#2

    chordpad::Chord getPad(int index) const;
    void setPad(int index, const chordpad::Chord& chord);
    void applyKeyAssign(int keyRoot, bool minor, bool jazz);

    bool getRootless() const { return rootlessFlag.load(); }
    void setRootless(bool shouldBeRootless) { rootlessFlag.store(shouldBeRootless); }
    bool getBassMode() const { return bassModeFlag.load(); }
    void setBassMode(bool shouldBeBassMode) { bassModeFlag.store(shouldBeBassMode); }

    /** Queue a pad press/release from the GUI. The audio thread turns
        these into MIDI output messages in the next processBlock. */
    void guiPadOn(int index, int velocity = 100);
    void guiPadOff(int index);

    // Display state for the editor (polled from a timer).
    bool isPadActive(int index) const { return padActive[index].load(); }
    bool isInputNoteOn(int midiNote) const { return inputNoteState[midiNote].load(); }
    bool isOutputNoteOn(int midiNote) const { return outputNoteState[midiNote].load(); }
    juce::String getDetectedChordName() const;

private:
    //==========================================================================
    // Pad configuration, guarded by configLock (written from the message
    // thread, read on the audio thread only at trigger time).
    juce::CriticalSection configLock;
    std::array<chordpad::Chord, numPads> pads;
    std::atomic<bool> rootlessFlag { false };
    std::atomic<bool> bassModeFlag { false };

    // GUI -> audio thread event queue (lock-free FIFO).
    struct GuiEvent { bool isOn; int pad; int velocity; };
    static constexpr int guiFifoSize = 1024;
    juce::AbstractFifo guiFifo { guiFifoSize };
    std::array<GuiEvent, guiFifoSize> guiFifoBuffer;
    void pushGuiEvent(bool isOn, int pad, int velocity);

    // Audio-thread-only state.
    std::array<std::vector<int>, numPads> activePadNotes;
    std::array<int, 128> noteRefCount {};
    std::bitset<128> heldInputNotes;
    bool detectionDirty = true;
    std::atomic<bool> allNotesOffRequested { false };

    // Display state (written on the audio thread, read by the editor).
    std::array<std::atomic<bool>, numPads> padActive {};
    std::array<std::atomic<bool>, 128> inputNoteState {};
    std::array<std::atomic<bool>, 128> outputNoteState {};
    juce::CriticalSection detectedNameLock;
    juce::String detectedName;

    // Trigger/release run only on the audio thread (GUI events are
    // drained there), so activePadNotes / noteRefCount need no locks.
    void triggerPad(int index, int velocity, juce::MidiBuffer& out, int samplePos);
    void releasePad(int index, juce::MidiBuffer& out, int samplePos);
    void flushAllNotesOff(juce::MidiBuffer& out, int samplePos);
    void updateDetection();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ChordPadVSTAudioProcessor)
};
