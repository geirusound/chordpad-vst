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
    All other incoming notes are analysed by the chord detector.

    SEQ mode is a chord-progression builder: while it is on, every
    pad press also appends a snapshot of that pad's chord to the next
    of 4 or 8 one-beat slots, the sequence can be previewed looping
    (tempo-synced like the arpeggiator, ARP settings applying within
    each beat), and the editor drags the whole progression out as one
    .mid file.

    The editor's big chord readout always shows the most recent
    chord event — a detected keyboard chord, a pressed pad, or the
    SEQ preview's current slot. When nothing is sounding it keeps
    the last chord, dimmed; "—" appears only before anything has
    ever played.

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

    /** TRIG: incoming notes C1-D#2 fire the pads. Off by default —
        with TRIG off those notes are ordinary notes (THRU forwarding
        + chord detection), so piano-roll notes never trigger pads. */
    bool getTrigEnabled() const { return trigFlag.load(); }
    void setTrigEnabled(bool shouldEnable) { trigFlag.store(shouldEnable); }

    //==========================================================================
    // Arpeggiator settings (message-thread writes, audio-thread reads).
    // Rate is a knob: snapped through musical divisions, or continuous
    // in FREE mode. Gate is a continuous knob, 5-100%.
    // Rate indices: 0=1/2, 1=1/4, 2=1/4D, 3=1/4T, 4=1/8, 5=1/8D,
    //               6=1/8T, 7=1/16, 8=1/16D, 9=1/16T, 10=1/32.
    static constexpr int numArpRates = 11;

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
    void setArpRateIndex(int index)
    {
        arpRateFlag.store(juce::jlimit(0, numArpRates - 1, index));
    }
    bool getArpFreeEnabled() const { return arpFreeFlag.load(); }
    void setArpFreeEnabled(bool shouldEnable)
    {
        // Start FREE from the current division so the speed does not
        // jump when the toggle flips.
        if (shouldEnable && ! arpFreeFlag.load())
            arpFreeBeatsFlag.store(arpStepPpqForRateIndex(arpRateFlag.load()));
        arpFreeFlag.store(shouldEnable);
    }
    /** FREE rate as a step length in beats (0.05-2.0). */
    double getArpFreeRateBeats() const { return arpFreeBeatsFlag.load(); }
    void setArpFreeRateBeats(double beats)
    {
        arpFreeBeatsFlag.store(juce::jlimit(0.05, 2.0, beats));
    }
    /** Current step length in beats, FREE or snapped. */
    double getArpStepBeats() const
    {
        return arpFreeFlag.load() ? arpFreeBeatsFlag.load()
                                  : arpStepPpqForRateIndex(arpRateFlag.load());
    }
    int getArpGatePercent() const { return arpGatePercentFlag.load(); }
    void setArpGatePercent(int percent)
    {
        arpGatePercentFlag.store(juce::jlimit(5, 100, percent));
    }
    double getArpGateFraction() const
    {
        return arpGatePercentFlag.load() / 100.0;
    }
    int getArpOctaves() const { return arpOctavesFlag.load(); }
    void setArpOctaves(int octaves) { arpOctavesFlag.store(juce::jlimit(1, 2, octaves)); }

    /** Note velocity (VEL knob, 1-127, default 110) for everything
        PAD MAN itself plays or writes: pads, arpeggiator, SEQ
        preview, on-screen keyboard, drag-exported .mid files.
        THRU-forwarded hardware-keyboard notes keep their own
        velocity and are not affected. */
    int getVelocity() const { return velocityFlag.load(); }
    void setVelocity(int velocity)
    {
        velocityFlag.store(juce::jlimit(1, 127, velocity));
    }

    static double arpStepPpqForRateIndex(int index)
    {
        static constexpr double steps[numArpRates] = {
            2.0, 1.0, 1.5, 2.0 / 3.0, 0.5, 0.75, 1.0 / 3.0,
            0.25, 0.375, 1.0 / 6.0, 0.125
        };
        return steps[juce::jlimit(0, numArpRates - 1, index)];
    }
    static const char* arpRateNameForIndex(int index)
    {
        static constexpr const char* names[numArpRates] = {
            "1/2", "1/4", "1/4D", "1/4T", "1/8", "1/8D", "1/8T",
            "1/16", "1/16D", "1/16T", "1/32"
        };
        return names[juce::jlimit(0, numArpRates - 1, index)];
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

    //==========================================================================
    // SEQ mode (message-thread writes, audio-thread reads).
    static constexpr int maxSeqSlots = 8;

    struct SeqSlot
    {
        bool filled = false;
        chordpad::Chord chord;
        int sourcePad = -1; // pad the snapshot came from (for lighting)
    };

    bool getSeqEnabled() const { return seqEnabledFlag.load(); }
    void setSeqEnabled(bool shouldEnable) { seqEnabledFlag.store(shouldEnable); }
    int getSeqSlotCount() const { return seqSlotCountFlag.load(); }
    void setSeqSlotCount(int count);
    bool isSeqPlaying() const { return seqPlayingFlag.load(); }
    void setSeqPlaying(bool shouldPlay) { seqPlayingFlag.store(shouldPlay); }

    /** Snapshot of all 8 slots (only the first getSeqSlotCount() are
        in use). */
    std::array<SeqSlot, maxSeqSlots> getSeqSlots() const;
    int getSeqCursor() const { return seqCursor.load(); }
    /** Slot the preview is currently sounding, or -1. */
    int getSeqCurrentSlot() const { return seqCurrentSlot.load(); }
    /** Bumped whenever slots/cursor change, so the editor can poll. */
    int getSeqVersion() const { return seqVersion.load(); }
    void clearSeq();
    /** Remove a filled slot; later slots shift left. */
    void removeSeqSlot(int index);
    /** Move a filled slot to a new position, shifting the slots in
        between. Unlike remove/clear this does not restart a running
        preview: the current beat finishes and the new order takes
        over from the next beat. */
    void moveSeqSlot(int fromIndex, int toIndex);

    // Display state for the editor (polled from a timer).
    bool isPadActive(int index) const { return padActive[(size_t) index].load(); }
    bool isInputNoteOn(int midiNote) const { return inputNoteState[(size_t) midiNote].load(); }
    bool isOutputNoteOn(int midiNote) const { return outputNoteState[(size_t) midiNote].load(); }

    /** The big readout: most recent chord event (detected keyboard
        chord, pressed pad, or SEQ preview slot). Empty only before
        anything has ever played. isDisplayChordActive() is false
        when the name is merely the last chord, kept dimmed. */
    juce::String getDisplayChordName() const;
    bool isDisplayChordActive() const { return displayChordActive.load(); }

private:
    //==========================================================================
    // Pad configuration, guarded by configLock (written from the message
    // thread, read on the audio thread only at trigger time).
    juce::CriticalSection configLock;
    std::array<chordpad::Chord, numPads> pads;
    std::atomic<bool> rootlessFlag { false };
    std::atomic<bool> bassModeFlag { false };
    std::atomic<bool> thruFlag { true };
    std::atomic<bool> trigFlag { false };
    std::atomic<bool> arpEnabledFlag { false };
    std::atomic<int> arpPatternFlag { (int) chordpad::ArpPattern::Up };
    std::atomic<int> arpRateFlag { 7 };      // 1/16
    std::atomic<bool> arpFreeFlag { false };
    std::atomic<double> arpFreeBeatsFlag { 0.25 };
    std::atomic<int> arpGatePercentFlag { 50 };
    std::atomic<int> arpOctavesFlag { 1 };
    std::atomic<int> velocityFlag { 110 };
    std::atomic<bool> seqEnabledFlag { false };
    std::atomic<int> seqSlotCountFlag { 4 };
    std::atomic<bool> seqPlayingFlag { false };

    // SEQ slots, guarded by configLock like the pads. Appends happen
    // on the audio thread (pad presses); edits on the message thread.
    std::array<SeqSlot, maxSeqSlots> seqSlots;
    std::atomic<int> seqCursor { 0 };
    std::atomic<int> seqCurrentSlot { -1 };
    std::atomic<int> seqVersion { 0 };
    // Bumped only by structural edits (remove/clear/count change), so
    // the preview can restart cleanly; appends do not interrupt it.
    std::atomic<int> seqEditVersion { 0 };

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
        bool fromMidi = false; // trigger-note press (vs mouse)
        std::vector<int> notes; // sounding-notes snapshot at press time
    };
    std::vector<HeldPad> heldPads; // press order; back() is most recent
    std::array<std::vector<int>, numPads> activePadNotes; // block notes
    std::array<int, 128> noteRefCount {};
    std::bitset<128> heldInputNotes;  // hardware keyboard (non-trigger)
    std::array<int, 128> inputNoteChannel {}; // for TRIG-toggle note-offs
    bool appliedTrig = false;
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
        double stepBeats = 0.25;   // knob rate (snapped or FREE)
        double gateFraction = 0.5; // knob gate, 0.05-1.0
        int octaves = 1;
        bool operator==(const ArpSettings& o) const
        {
            const auto close = [] (double a, double b)
            {
                return std::abs(a - b) < 1.0e-12;
            };
            return enabled == o.enabled && pattern == o.pattern
                && close(stepBeats, o.stepBeats)
                && close(gateFraction, o.gateFraction)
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

    // SEQ preview state (audio thread only). One slot per beat;
    // within a beat the chord sounds as a block, or arpeggiated when
    // ARP is on. Times are ppq, on the same clock as the arpeggiator.
    bool seqPreviewActive = false;
    bool appliedSeqEnabled = false;
    int appliedSeqEditVersion = 0;
    int seqNextSlotToPlay = 0;     // index into the filled-slot list
    int seqCurrentFilledIndex = -1;
    double seqNextBeatPpq = 0.0;
    bool seqBeatScheduled = false;
    std::vector<int> seqBlockNotes; // block notes of the current beat
    std::vector<int> seqArpOrder;
    long long seqArpStepCounter = 0;
    int seqArpCurrentNote = -1;
    int seqArpPreviousRandomNote = -1;
    double seqArpNextStepPpq = 0.0;
    double seqArpNoteOffPpq = 0.0;
    double seqBeatEndPpq = 0.0;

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
    // Big-readout state. displaySource tracks which event last set
    // the name so releases only dim their own display.
    enum class DisplaySource { None, Input, Pad, Seq };
    juce::CriticalSection displayNameLock;
    juce::String displayChordName;
    std::atomic<bool> displayChordActive { false };
    DisplaySource displaySource = DisplaySource::None;
    int displaySourcePad = -1;

    // Trigger/release run only on the audio thread (GUI events are
    // drained there), so activePadNotes / noteRefCount need no locks.
    void triggerPad(int index, int velocity, juce::MidiBuffer& out, int samplePos,
                    double pressPpq, bool transportPlaying,
                    bool fromMidi = false);
    void applyTrigChange(juce::MidiBuffer& out, int samplePos,
                         double nowPpq, bool transportPlaying);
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

    // SEQ preview + readout helpers (audio thread only).
    void appendSeqSlot(int padIndex, const chordpad::Chord& chord);
    // Filled slots in order, paired with their slot index.
    std::vector<std::pair<int, SeqSlot>> filledSeqSlots() const;
    void applySeqControlChanges(juce::MidiBuffer& out, int samplePos,
                                double nowPpq, bool transportPlaying);
    void startSeqPreview(double nowPpq, bool transportPlaying);
    void stopSeqPreview(juce::MidiBuffer& out, int samplePos);
    void stopSeqNotes(juce::MidiBuffer& out, int samplePos);
    void serviceSeq(juce::MidiBuffer& out, int samplePos, double nowPpq);
    void seqNoteOn(int note, juce::MidiBuffer& out, int samplePos);
    void seqNoteOff(int note, juce::MidiBuffer& out, int samplePos);
    void setDisplayChord(const juce::String& name, DisplaySource source,
                         int sourcePad = -1);
    void dimDisplayChord(DisplaySource source, int sourcePad = -1);
    // If the SEQ preview is sounding, hand the readout back to its
    // current slot instead of dimming. Caller holds displayNameLock.
    bool restoreSeqDisplayLocked();

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ChordPadVSTAudioProcessor)
};
