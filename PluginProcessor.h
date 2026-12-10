#pragma once

#include <JuceHeader.h>
#include <array>
#include <bitset>
#include <random>
#include <vector>

#include "ChordTheory.h"

//==============================================================================
/** PAD MAN (CHORD) — a MIDI chord generator.

    The pads hold chords (ported 1:1 from the iOS ChordPad). Pressing a
    pad — with the mouse, or via an incoming MIDI note in the trigger
    range C1-D#2 (24-39) — sends the chord's notes to the plugin's MIDI
    output for the host to route to another channel/instrument. With
    ARP on, the most recently pressed held pad arpeggiates instead of
    sounding as a block chord, tempo-synced to the host grid while the
    transport plays and free-running from the press while it is stopped.
    All other incoming notes are analysed by the chord detector, whose
    result the editor shows in its big readout.

    Incoming notes outside the trigger range feed the chord detector
    and — while THRU is on (the default) — are also forwarded to the
    MIDI output, so the synth receiving PAD MAN's output plays what
    the user plays. The on-screen keyboard can be played with the
    mouse the same way.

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

    using juce::AudioProcessor::processBlock;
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

    /** THRU: forward played (non-trigger) input notes to the MIDI
        output as well as to the detector. On by default. */
    bool getThru() const { return thruFlag.load(); }
    void setThru(bool shouldThru) { thruFlag.store(shouldThru); }

    //==========================================================================
    // Arpeggiator settings (message-thread writes, audio-thread reads).
    // Rate indices: 0=1/4, 1=1/8, 2=1/8T, 3=1/16, 4=1/16T.
    // Gate indices: 0=25%, 1=50%, 2=75%, 3=100%.
    bool getArpEnabled() const { return arpEnabledFlag.load(); }
    void setArpEnabled(bool shouldEnable) { arpEnabledFlag.store(shouldEnable); }
    chordpad::ArpPattern getArpPattern() const
    {
        return (chordpad::ArpPattern) arpPatternFlag.load();
    }
    void setArpPattern(chordpad::ArpPattern pattern)
    {
        arpPatternFlag.store((int) pattern);
    }
    int getArpRateIndex() const { return arpRateFlag.load(); }
    void setArpRateIndex(int index) { arpRateFlag.store(juce::jlimit(0, 4, index)); }
    int getArpGateIndex() const { return arpGateFlag.load(); }
    void setArpGateIndex(int index) { arpGateFlag.store(juce::jlimit(0, 3, index)); }
    int getArpOctaves() const { return arpOctavesFlag.load(); }
    void setArpOctaves(int octaves) { arpOctavesFlag.store(juce::jlimit(1, 2, octaves)); }

    static double arpStepPpqForRateIndex(int index)
    {
        static constexpr double steps[5] = { 1.0, 0.5, 1.0 / 3.0, 0.25, 1.0 / 6.0 };
        return steps[juce::jlimit(0, 4, index)];
    }
    static double arpGateFractionForIndex(int index)
    {
        static constexpr double gates[4] = { 0.25, 0.50, 0.75, 1.0 };
        return gates[juce::jlimit(0, 3, index)];
    }

    /** Queue a pad press/release from the GUI. The audio thread turns
        these into MIDI output messages in the next processBlock. */
    void guiPadOn(int index, int velocity = 100);
    void guiPadOff(int index);

    /** Queue an on-screen-keyboard note on/off from the GUI. Key notes
        are forwarded to the MIDI output and held for chord detection,
        exactly like notes played on a hardware MIDI keyboard. */
    void guiKeyOn(int midiNote, int velocity = 100);
    void guiKeyOff(int midiNote);

    // Display state for the editor (polled from a timer).
    bool isPadActive(int index) const { return padActive[(size_t) index].load(); }
    bool isInputNoteOn(int midiNote) const { return inputNoteState[(size_t) midiNote].load(); }
    bool isOutputNoteOn(int midiNote) const { return outputNoteState[(size_t) midiNote].load(); }
    juce::String getDetectedChordName() const;

private:
    //==========================================================================
    // Pad configuration, guarded by configLock (written from the message
    // thread, read on the audio thread only at trigger time).
    juce::CriticalSection configLock;
    std::array<chordpad::Chord, numPads> pads;
    std::atomic<bool> rootlessFlag { false };
    std::atomic<bool> bassModeFlag { false };
    std::atomic<bool> thruFlag { true };
    std::atomic<bool> arpEnabledFlag { false };
    std::atomic<int> arpPatternFlag { (int) chordpad::ArpPattern::Up };
    std::atomic<int> arpRateFlag { 3 };      // 1/16
    std::atomic<int> arpGateFlag { 1 };      // 50%
    std::atomic<int> arpOctavesFlag { 1 };

    // GUI -> audio thread event queue (lock-free FIFO). isPad selects
    // between a pad event (index = pad number) and an on-screen
    // keyboard event (index = MIDI note number).
    struct GuiEvent { bool isPad; bool isOn; int index; int velocity; };
    static constexpr int guiFifoSize = 1024;
    juce::AbstractFifo guiFifo { guiFifoSize };
    std::array<GuiEvent, guiFifoSize> guiFifoBuffer;
    void pushGuiEvent(bool isPad, bool isOn, int index, int velocity);

    // Audio-thread-only state.
    struct HeldPad
    {
        int index = -1;
        int velocity = 100;
        std::vector<int> notes; // sounding-notes snapshot at press time
    };
    std::vector<HeldPad> heldPads; // press order; back() is most recent
    std::array<std::vector<int>, numPads> activePadNotes; // block notes
    std::array<int, 128> noteRefCount {};
    std::bitset<128> heldInputNotes;  // hardware keyboard (non-trigger)
    std::bitset<128> heldGuiNotes;    // on-screen keyboard (mouse)
    bool detectionDirty = true;
    std::atomic<bool> allNotesOffRequested { false };

    // Arpeggiator state (audio thread only). Times are in quarter
    // notes (ppq): host ppq while the transport plays, a free-running
    // ppq clock while it is stopped.
    struct ArpSettings
    {
        bool enabled = false;
        chordpad::ArpPattern pattern = chordpad::ArpPattern::Up;
        int rateIndex = 3;
        int gateIndex = 1;
        int octaves = 1;
        bool operator==(const ArpSettings& o) const
        {
            return enabled == o.enabled && pattern == o.pattern
                && rateIndex == o.rateIndex && gateIndex == o.gateIndex
                && octaves == o.octaves;
        }
        bool operator!=(const ArpSettings& o) const { return ! (*this == o); }
    };
    ArpSettings appliedArpSettings;
    int arpSourcePad = -1;
    std::vector<int> arpOrder;       // step order / random pool
    long long arpStepCounter = 0;
    int arpCurrentNote = -1;
    int arpPreviousRandomNote = -1;
    double arpLastStepPpq = 0.0;
    double arpNextStepPpq = 0.0;
    double arpNoteOffPpq = 0.0;
    bool arpStepScheduled = false;
    std::mt19937 arpRng { 0x5041444du }; // "PADM"

    double currentSampleRate = 44100.0;
    double currentBpm = 120.0;
    double freeRunPpq = 0.0;
    double lastBlockEndPpq = 0.0;
    bool wasPlaying = false;
    bool havePlayheadPpq = false;

    // Display state (written on the audio thread, read by the editor).
    std::array<std::atomic<bool>, numPads> padActive {};
    std::array<std::atomic<bool>, 128> inputNoteState {};
    std::array<std::atomic<bool>, 128> outputNoteState {};
    juce::CriticalSection detectedNameLock;
    juce::String detectedName;

    // Trigger/release run only on the audio thread (GUI events are
    // drained there), so activePadNotes / noteRefCount need no locks.
    void triggerPad(int index, int velocity, juce::MidiBuffer& out, int samplePos,
                    double pressPpq, bool transportPlaying);
    void releasePad(int index, juce::MidiBuffer& out, int samplePos,
                    double releasePpq, bool transportPlaying);
    void soundBlockPad(const HeldPad& held, juce::MidiBuffer& out, int samplePos);
    void releaseBlockPad(int index, juce::MidiBuffer& out, int samplePos);
    void startArpForMostRecentPad(juce::MidiBuffer& out, int samplePos,
                                  double nowPpq, bool transportPlaying);
    void rebuildArpOrder();
    void scheduleArpFirstStep(double nowPpq, bool transportPlaying);
    void stopArpNote(juce::MidiBuffer& out, int samplePos);
    void serviceArp(juce::MidiBuffer& out, int samplePos, double nowPpq);
    void applyArpSettingsIfChanged(juce::MidiBuffer& out, int samplePos,
                                   double nowPpq, bool transportPlaying);
    ArpSettings readArpSettings() const;
    void guiKeyNoteOn(int midiNote, int velocity, juce::MidiBuffer& out, int samplePos);
    void guiKeyNoteOff(int midiNote, juce::MidiBuffer& out, int samplePos);
    void refreshInputNoteState(int midiNote);
    void flushAllNotesOff(juce::MidiBuffer& out, int samplePos);
    void updateDetection();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ChordPadVSTAudioProcessor)
};
